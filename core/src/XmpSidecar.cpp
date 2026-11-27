#include "janus/core/XmpSidecar.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include <algorithm>
#include <memory>
#include <vector>

namespace janus::core {

namespace {

constexpr qint64 kMaxSidecarBytes = 4LL * 1024 * 1024;

const QString kNsX   = QStringLiteral("adobe:ns:meta/");
const QString kNsRdf = QStringLiteral("http://www.w3.org/1999/02/22-rdf-syntax-ns#");
const QString kNsXmp = QStringLiteral("http://ns.adobe.com/xap/1.0/");
const QString kNsDc  = QStringLiteral("http://purl.org/dc/elements/1.1/");
const QString kNsLr  = QStringLiteral("http://ns.adobe.com/lightroom/1.0/");
const QString kNsXml = QStringLiteral("http://www.w3.org/XML/1998/namespace");

struct XmlAttr {
    QString nsUri;
    QString prefix;
    QString localName;
    QString value;
};

struct XmlNsDecl {
    QString prefix;
    QString nsUri;
};

struct XmlNode {
    enum class Kind { Element, Text, Comment, PI };
    Kind kind = Kind::Element;
    QString nsUri;
    QString prefix;
    QString localName;
    QString text;          // Text / Comment / PI data
    QString piTarget;      // PI target
    QVector<XmlNsDecl> nsDecls;
    QVector<XmlAttr>   attrs;
    std::vector<std::unique_ptr<XmlNode>> children;

    QString combinedText() const {
        QString out;
        for (const auto& ch : children) {
            if (ch->kind == Kind::Text) out += ch->text;
        }
        return out;
    }

    XmlNode* findChild(const QString& uri, const QString& local) const {
        for (const auto& ch : children) {
            if (ch->kind == Kind::Element && ch->nsUri == uri && ch->localName == local)
                return ch.get();
        }
        return nullptr;
    }

    XmlNode* findDescendant(const QString& uri, const QString& local) const {
        for (const auto& ch : children) {
            if (ch->kind != Kind::Element) continue;
            if (ch->nsUri == uri && ch->localName == local) return ch.get();
            if (XmlNode* found = ch->findDescendant(uri, local)) return found;
        }
        return nullptr;
    }

    void removeChildren(const QString& uri, const QString& local) {
        children.erase(
            std::remove_if(children.begin(), children.end(),
                           [&](const std::unique_ptr<XmlNode>& ch) {
                               return ch->kind == Kind::Element
                                      && ch->nsUri == uri
                                      && ch->localName == local;
                           }),
            children.end());
    }

    const XmlAttr* findAttr(const QString& uri, const QString& local) const {
        for (const auto& a : attrs) {
            if (a.nsUri == uri && a.localName == local) return &a;
        }
        return nullptr;
    }

    void setAttr(const QString& uri, const QString& pfx, const QString& local, const QString& val) {
        for (auto& a : attrs) {
            if (a.nsUri == uri && a.localName == local) {
                a.value = val;
                return;
            }
        }
        attrs.push_back({uri, pfx, local, val});
    }

    void removeAttr(const QString& uri, const QString& local) {
        attrs.erase(
            std::remove_if(attrs.begin(), attrs.end(),
                           [&](const XmlAttr& a) { return a.nsUri == uri && a.localName == local; }),
            attrs.end());
    }

    void ensureNsDecl(const QString& pfx, const QString& uri) {
        for (const auto& d : nsDecls) {
            if (d.nsUri == uri && d.prefix == pfx) return;
        }
        nsDecls.push_back({pfx, uri});
    }
};

struct XmlDoc {
    std::vector<std::unique_ptr<XmlNode>> topNodes;
    XmlNode* rootElement = nullptr;
};

bool parseXmlDocument(const QByteArray& bytes, XmlDoc& outDoc, QString& errorOut) {
    QXmlStreamReader xr(bytes);
    xr.setNamespaceProcessing(true);

    QVector<XmlNode*> stack;
    while (!xr.atEnd()) {
        const auto token = xr.readNext();
        if (token == QXmlStreamReader::StartElement) {
            auto node = std::make_unique<XmlNode>();
            node->kind = XmlNode::Kind::Element;
            node->nsUri = xr.namespaceUri().toString();
            node->prefix = xr.prefix().toString();
            node->localName = xr.name().toString();
            for (const auto& nd : xr.namespaceDeclarations()) {
                node->nsDecls.push_back({nd.prefix().toString(), nd.namespaceUri().toString()});
            }
            for (const auto& a : xr.attributes()) {
                node->attrs.push_back({a.namespaceUri().toString(), a.prefix().toString(),
                                       a.name().toString(), a.value().toString()});
            }
            XmlNode* raw = node.get();
            if (stack.isEmpty()) {
                outDoc.rootElement = raw;
                outDoc.topNodes.push_back(std::move(node));
            } else {
                stack.back()->children.push_back(std::move(node));
            }
            stack.push_back(raw);
        } else if (token == QXmlStreamReader::EndElement) {
            if (!stack.isEmpty()) stack.pop_back();
        } else if (token == QXmlStreamReader::Characters) {
            if (!stack.isEmpty()) {
                const QString txt = xr.text().toString();
                if (!xr.isWhitespace() || !stack.back()->children.empty()) {
                    // Keep meaningful text; skip pure indentation whitespace so pretty output stays clean.
                    if (!xr.isWhitespace()) {
                        auto node = std::make_unique<XmlNode>();
                        node->kind = XmlNode::Kind::Text;
                        node->text = txt;
                        stack.back()->children.push_back(std::move(node));
                    }
                }
            }
        } else if (token == QXmlStreamReader::Comment) {
            auto node = std::make_unique<XmlNode>();
            node->kind = XmlNode::Kind::Comment;
            node->text = xr.text().toString();
            if (stack.isEmpty()) outDoc.topNodes.push_back(std::move(node));
            else stack.back()->children.push_back(std::move(node));
        } else if (token == QXmlStreamReader::ProcessingInstruction) {
            auto node = std::make_unique<XmlNode>();
            node->kind = XmlNode::Kind::PI;
            node->piTarget = xr.processingInstructionTarget().toString();
            node->text = xr.processingInstructionData().toString();
            if (stack.isEmpty()) outDoc.topNodes.push_back(std::move(node));
            else stack.back()->children.push_back(std::move(node));
        }
    }

    if (xr.hasError()) {
        errorOut = qtTrId("XMP 文件 XML 解析失败（第 %1 行，第 %2 列）：%3")
                       .arg(xr.lineNumber())
                       .arg(xr.columnNumber())
                       .arg(xr.errorString());
        return false;
    }
    if (!outDoc.rootElement) {
        errorOut = qtTrId("XMP 文件缺少根元素。");
        return false;
    }
    return true;
}

void writeNode(QXmlStreamWriter& xw, const XmlNode& node) {
    switch (node.kind) {
    case XmlNode::Kind::Text:
        xw.writeCharacters(node.text);
        return;
    case XmlNode::Kind::Comment:
        xw.writeComment(node.text);
        return;
    case XmlNode::Kind::PI:
        xw.writeProcessingInstruction(node.piTarget, node.text);
        return;
    case XmlNode::Kind::Element:
        break;
    }

    const QString qname = node.prefix.isEmpty()
        ? node.localName
        : node.prefix + QLatin1Char(':') + node.localName;
    xw.writeStartElement(qname);
    for (const auto& nd : node.nsDecls) {
        if (nd.prefix.isEmpty())
            xw.writeAttribute(QStringLiteral("xmlns"), nd.nsUri);
        else
            xw.writeAttribute(QStringLiteral("xmlns:") + nd.prefix, nd.nsUri);
    }
    for (const auto& a : node.attrs) {
        const QString aqname = a.prefix.isEmpty()
            ? a.localName
            : a.prefix + QLatin1Char(':') + a.localName;
        xw.writeAttribute(aqname, a.value);
    }
    for (const auto& ch : node.children) writeNode(xw, *ch);
    xw.writeEndElement();
}

QByteArray serializeXmlDocument(const XmlDoc& doc) {
    QByteArray out;
    QBuffer buf(&out);
    buf.open(QIODevice::WriteOnly);
    QXmlStreamWriter xw(&buf);
    xw.setAutoFormatting(true);
    xw.setAutoFormattingIndent(2);
    xw.writeStartDocument(QStringLiteral("1.0"));
    for (const auto& node : doc.topNodes) writeNode(xw, *node);
    xw.writeEndDocument();
    return out;
}

std::unique_ptr<XmlNode> makeElement(const QString& uri, const QString& pfx, const QString& local) {
    auto n = std::make_unique<XmlNode>();
    n->kind = XmlNode::Kind::Element;
    n->nsUri = uri;
    n->prefix = pfx;
    n->localName = local;
    return n;
}

std::unique_ptr<XmlNode> makeText(const QString& txt) {
    auto n = std::make_unique<XmlNode>();
    n->kind = XmlNode::Kind::Text;
    n->text = txt;
    return n;
}

QString readAltText(const XmlNode* parent, const QString& uri, const QString& local) {
    if (!parent) return {};
    const XmlNode* field = parent->findChild(uri, local);
    if (!field) return {};
    const XmlNode* alt = field->findChild(kNsRdf, QStringLiteral("Alt"));
    if (!alt) return field->combinedText().trimmed();

    QString fallback;
    for (const auto& ch : alt->children) {
        if (ch->kind != XmlNode::Kind::Element || ch->nsUri != kNsRdf
            || ch->localName != QLatin1String("li"))
            continue;
        const QString val = ch->combinedText();
        if (fallback.isEmpty()) fallback = val;
        if (const XmlAttr* lang = ch->findAttr(kNsXml, QStringLiteral("lang"))) {
            if (lang->value == QLatin1String("x-default")) return val;
        }
    }
    return fallback;
}

QStringList readBagList(const XmlNode* parent, const QString& uri, const QString& local) {
    QStringList out;
    if (!parent) return out;
    const XmlNode* field = parent->findChild(uri, local);
    if (!field) return out;
    const XmlNode* bag = field->findChild(kNsRdf, QStringLiteral("Bag"));
    if (!bag) bag = field->findChild(kNsRdf, QStringLiteral("Seq"));
    if (!bag) return out;
    for (const auto& ch : bag->children) {
        if (ch->kind == XmlNode::Kind::Element && ch->nsUri == kNsRdf
            && ch->localName == QLatin1String("li")) {
            const QString s = ch->combinedText().trimmed();
            if (!s.isEmpty() && !out.contains(s)) out.push_back(s);
        }
    }
    return out;
}

void writeAltText(XmlNode* desc, const QString& uri, const QString& pfx,
                  const QString& local, const QString& text) {
    desc->removeChildren(uri, local);
    const QString cleaned = text.trimmed();
    if (cleaned.isEmpty()) return;
    auto field = makeElement(uri, pfx, local);
    auto alt = makeElement(kNsRdf, QStringLiteral("rdf"), QStringLiteral("Alt"));
    auto li = makeElement(kNsRdf, QStringLiteral("rdf"), QStringLiteral("li"));
    li->setAttr(kNsXml, QStringLiteral("xml"), QStringLiteral("lang"), QStringLiteral("x-default"));
    li->children.push_back(makeText(cleaned));
    alt->children.push_back(std::move(li));
    field->children.push_back(std::move(alt));
    desc->children.push_back(std::move(field));
}

void writeBagList(XmlNode* desc, const QString& uri, const QString& pfx,
                  const QString& local, const QStringList& values) {
    desc->removeChildren(uri, local);
    QStringList dedup;
    for (const QString& raw : values) {
        const QString s = raw.trimmed();
        if (!s.isEmpty() && !dedup.contains(s)) dedup.push_back(s);
    }
    if (dedup.isEmpty()) return;
    auto field = makeElement(uri, pfx, local);
    auto bag = makeElement(kNsRdf, QStringLiteral("rdf"), QStringLiteral("Bag"));
    for (const QString& item : dedup) {
        auto li = makeElement(kNsRdf, QStringLiteral("rdf"), QStringLiteral("li"));
        li->children.push_back(makeText(item));
        bag->children.push_back(std::move(li));
    }
    field->children.push_back(std::move(bag));
    desc->children.push_back(std::move(field));
}

XmlDoc createBlankXmpDocument() {
    XmlDoc doc;
    auto xmpmeta = makeElement(kNsX, QStringLiteral("x"), QStringLiteral("xmpmeta"));
    xmpmeta->ensureNsDecl(QStringLiteral("x"), kNsX);
    xmpmeta->setAttr(kNsX, QStringLiteral("x"), QStringLiteral("xmptk"), QStringLiteral("JanusPic"));

    auto rdf = makeElement(kNsRdf, QStringLiteral("rdf"), QStringLiteral("RDF"));
    rdf->ensureNsDecl(QStringLiteral("rdf"), kNsRdf);

    auto desc = makeElement(kNsRdf, QStringLiteral("rdf"), QStringLiteral("Description"));
    desc->setAttr(kNsRdf, QStringLiteral("rdf"), QStringLiteral("about"), QString());
    desc->ensureNsDecl(QStringLiteral("xmp"), kNsXmp);
    desc->ensureNsDecl(QStringLiteral("dc"), kNsDc);
    desc->ensureNsDecl(QStringLiteral("lr"), kNsLr);

    rdf->children.push_back(std::move(desc));
    xmpmeta->children.push_back(std::move(rdf));
    doc.rootElement = xmpmeta.get();
    doc.topNodes.push_back(std::move(xmpmeta));
    return doc;
}

XmlNode* ensureDescriptionNode(XmlDoc& doc) {
    if (!doc.rootElement) return nullptr;
    XmlNode* rdf = (doc.rootElement->nsUri == kNsRdf && doc.rootElement->localName == QLatin1String("RDF"))
        ? doc.rootElement
        : doc.rootElement->findDescendant(kNsRdf, QStringLiteral("RDF"));
    if (!rdf) {
        auto newRdf = makeElement(kNsRdf, QStringLiteral("rdf"), QStringLiteral("RDF"));
        newRdf->ensureNsDecl(QStringLiteral("rdf"), kNsRdf);
        rdf = newRdf.get();
        doc.rootElement->children.push_back(std::move(newRdf));
    }
    XmlNode* desc = rdf->findChild(kNsRdf, QStringLiteral("Description"));
    if (!desc) {
        auto newDesc = makeElement(kNsRdf, QStringLiteral("rdf"), QStringLiteral("Description"));
        newDesc->setAttr(kNsRdf, QStringLiteral("rdf"), QStringLiteral("about"), QString());
        desc = newDesc.get();
        rdf->children.push_back(std::move(newDesc));
    }
    // Ensure required namespace prefixes exist on rdf:Description (or ancestors).
    auto hasNs = [&](const QString& uri) {
        for (const auto& d : doc.rootElement->nsDecls) if (d.nsUri == uri) return true;
        for (const auto& d : rdf->nsDecls) if (d.nsUri == uri) return true;
        for (const auto& d : desc->nsDecls) if (d.nsUri == uri) return true;
        return false;
    };
    if (!hasNs(kNsXmp)) desc->ensureNsDecl(QStringLiteral("xmp"), kNsXmp);
    if (!hasNs(kNsDc)) desc->ensureNsDecl(QStringLiteral("dc"), kNsDc);
    if (!hasNs(kNsLr)) desc->ensureNsDecl(QStringLiteral("lr"), kNsLr);
    return desc;
}

bool isValidDiskImageTarget(const QString& imagePath, QString& errorOut) {
    const QString trimmed = imagePath.trimmed();
    if (trimmed.isEmpty()) {
        errorOut = qtTrId("目标图片路径为空，无法读写 XMP 元数据。");
        return false;
    }
    const QFileInfo fi(trimmed);
    if (!fi.exists() || !fi.isFile()) {
        errorOut = qtTrId("目标图片不存在或不是本地磁盘文件，不支持 XMP 写回。");
        return false;
    }
    return true;
}

}  // namespace

QString sidecarPathForImage(const QString& imagePath) {
    const QString trimmed = imagePath.trimmed();
    if (trimmed.isEmpty()) return {};
    return QDir::cleanPath(QFileInfo(trimmed).absoluteFilePath()) + QStringLiteral(".xmp");
}

QString resolveSidecarPathForImage(const QString& imagePath) {
    const QString primary = sidecarPathForImage(imagePath);
    if (primary.isEmpty()) return {};
    if (QFileInfo::exists(primary)) return primary;
    const QFileInfo fi(imagePath);
    const QString stemPath = QDir::cleanPath(
        fi.absolutePath() + QLatin1Char('/') + fi.completeBaseName() + QStringLiteral(".xmp"));
    if (QFileInfo::exists(stemPath)) return stemPath;
    return primary;
}

XmpSnapshot captureXmpSnapshot(const QString& sidecarPath, QString* errorOut) {
    XmpSnapshot snap;
    if (sidecarPath.isEmpty()) return snap;
    const QFileInfo fi(sidecarPath);
    if (!fi.exists()) return snap;
    if (!fi.isFile()) {
        if (errorOut) *errorOut = qtTrId("XMP 目标路径不是普通文件。");
        return snap;
    }
    if (fi.size() > kMaxSidecarBytes) {
        if (errorOut) *errorOut = qtTrId("XMP 文件超过大小限制（4 MB）。");
        return snap;
    }
    QFile f(sidecarPath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (errorOut) *errorOut = qtTrId("无法读取 XMP 文件：%1").arg(f.errorString());
        return snap;
    }
    const QByteArray bytes = f.readAll();
    snap.existed = true;
    snap.mtimeMs = fi.lastModified().toMSecsSinceEpoch();
    snap.size = bytes.size();
    snap.sha256 = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    return snap;
}

XmpReadResult readXmpSidecar(const QString& imagePath) {
    XmpReadResult res;
    QString targetErr;
    if (!isValidDiskImageTarget(imagePath, targetErr)) {
        res.status = XmpReadStatus::UnsupportedTarget;
        res.error = targetErr;
        return res;
    }

    res.sidecarPath = resolveSidecarPathForImage(imagePath);
    const QFileInfo fi(res.sidecarPath);
    if (!fi.exists()) {
        res.status = XmpReadStatus::NotFound;
        res.snapshot.existed = false;
        return res;
    }
    if (!fi.isFile()) {
        res.status = XmpReadStatus::IoError;
        res.error = qtTrId("XMP 旁车路径不是普通文件。");
        return res;
    }
    if (fi.size() > kMaxSidecarBytes) {
        res.status = XmpReadStatus::IoError;
        res.error = qtTrId("XMP 旁车文件过大（超过 4 MB）。");
        return res;
    }

    QFile f(res.sidecarPath);
    if (!f.open(QIODevice::ReadOnly)) {
        res.status = XmpReadStatus::IoError;
        res.error = qtTrId("无法打开 XMP 文件：%1").arg(f.errorString());
        return res;
    }
    const QByteArray bytes = f.readAll();
    res.snapshot.existed = true;
    res.snapshot.mtimeMs = fi.lastModified().toMSecsSinceEpoch();
    res.snapshot.size = bytes.size();
    res.snapshot.sha256 = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);

    XmlDoc doc;
    QString parseErr;
    if (!parseXmlDocument(bytes, doc, parseErr)) {
        res.status = XmpReadStatus::ParseError;
        res.error = parseErr;
        return res;
    }

    const XmlNode* rdf = (doc.rootElement->nsUri == kNsRdf && doc.rootElement->localName == QLatin1String("RDF"))
        ? doc.rootElement
        : doc.rootElement->findDescendant(kNsRdf, QStringLiteral("RDF"));
    const XmlNode* desc = rdf ? rdf->findChild(kNsRdf, QStringLiteral("Description")) : nullptr;
    if (!desc) {
        res.status = XmpReadStatus::ParseError;
        res.error = qtTrId("XMP 文件缺少 rdf:Description 节点。");
        return res;
    }

    // xmp:Rating (attribute or child element)
    QString ratingStr;
    if (const XmlAttr* rAttr = desc->findAttr(kNsXmp, QStringLiteral("Rating"))) {
        ratingStr = rAttr->value.trimmed();
    } else if (const XmlNode* rChild = desc->findChild(kNsXmp, QStringLiteral("Rating"))) {
        ratingStr = rChild->combinedText().trimmed();
    }
    if (!ratingStr.isEmpty()) {
        bool ok = false;
        const int val = ratingStr.toInt(&ok);
        if (ok) res.metadata.rating = std::clamp(val, 0, 5);
    }

    res.metadata.title = readAltText(desc, kNsDc, QStringLiteral("title"));
    res.metadata.description = readAltText(desc, kNsDc, QStringLiteral("description"));
    res.metadata.keywords = readBagList(desc, kNsDc, QStringLiteral("subject"));
    res.metadata.hierarchicalKeywords = readBagList(desc, kNsLr, QStringLiteral("hierarchicalSubject"));
    res.status = XmpReadStatus::Ok;
    return res;
}

XmpWriteResult writeXmpSidecar(const QString& imagePath,
                               const XmpMetadata& metadata,
                               const XmpSnapshot& expectedSnapshot,
                               XmpWritePolicy policy) {
    XmpWriteResult res;
    QString targetErr;
    if (!isValidDiskImageTarget(imagePath, targetErr)) {
        res.status = XmpWriteStatus::UnsupportedTarget;
        res.error = targetErr;
        return res;
    }

    res.sidecarPath = resolveSidecarPathForImage(imagePath);

    QString snapErr;
    const XmpSnapshot current = captureXmpSnapshot(res.sidecarPath, &snapErr);
    if (!snapErr.isEmpty()) {
        res.status = XmpWriteStatus::IoError;
        res.error = snapErr;
        return res;
    }

    if (policy == XmpWritePolicy::CheckConflict && !expectedSnapshot.matches(current)) {
        res.status = XmpWriteStatus::Conflict;
        res.error = qtTrId("XMP 文件已被外部程序修改，请选择覆盖或重新加载外部版本。");
        return res;
    }

    XmlDoc doc;
    if (current.existed) {
        QFile f(res.sidecarPath);
        if (!f.open(QIODevice::ReadOnly)) {
            res.status = XmpWriteStatus::IoError;
            res.error = qtTrId("无法读取现有 XMP 文件：%1").arg(f.errorString());
            return res;
        }
        const QByteArray existingBytes = f.readAll();
        QString parseErr;
        if (!parseXmlDocument(existingBytes, doc, parseErr)) {
            if (policy == XmpWritePolicy::CheckConflict) {
                res.status = XmpWriteStatus::ParseError;
                res.error = parseErr;
                return res;
            }
            doc = createBlankXmpDocument();
        }
    } else {
        doc = createBlankXmpDocument();
    }

    XmlNode* desc = ensureDescriptionNode(doc);
    if (!desc) {
        res.status = XmpWriteStatus::ParseError;
        res.error = qtTrId("无法构造 XMP rdf:Description 节点。");
        return res;
    }

    // Update rating cleanly (remove child element if present so attribute is single source of truth).
    desc->removeChildren(kNsXmp, QStringLiteral("Rating"));
    const int clampedRating = std::clamp(metadata.rating, 0, 5);
    desc->setAttr(kNsXmp, QStringLiteral("xmp"), QStringLiteral("Rating"),
                  QString::number(clampedRating));

    writeAltText(desc, kNsDc, QStringLiteral("dc"), QStringLiteral("title"), metadata.title);
    writeAltText(desc, kNsDc, QStringLiteral("dc"), QStringLiteral("description"), metadata.description);

    // Keep dc:subject in sync with both flat keywords and leaf segments of hierarchical keywords.
    QStringList flatSubjects;
    for (const QString& kw : metadata.keywords) {
        const QString s = kw.trimmed();
        if (!s.isEmpty() && !flatSubjects.contains(s)) flatSubjects.push_back(s);
    }
    QStringList hierClean;
    for (const QString& h : metadata.hierarchicalKeywords) {
        QStringList segs;
        for (const QString& rawSeg : h.split(QLatin1Char('|'), Qt::SkipEmptyParts)) {
            const QString seg = rawSeg.trimmed();
            if (!seg.isEmpty()) segs.push_back(seg);
        }
        if (segs.isEmpty()) continue;
        const QString joined = segs.join(QLatin1Char('|'));
        if (!hierClean.contains(joined)) hierClean.push_back(joined);
        const QString leaf = segs.last();
        if (!flatSubjects.contains(leaf)) flatSubjects.push_back(leaf);
    }

    writeBagList(desc, kNsDc, QStringLiteral("dc"), QStringLiteral("subject"), flatSubjects);
    writeBagList(desc, kNsLr, QStringLiteral("lr"), QStringLiteral("hierarchicalSubject"), hierClean);

    const QByteArray payload = serializeXmlDocument(doc);
    QSaveFile out(res.sidecarPath);
    if (!out.open(QIODevice::WriteOnly) || out.write(payload) != payload.size() || !out.commit()) {
        out.cancelWriting();
        res.status = XmpWriteStatus::IoError;
        res.error = qtTrId("原子写入 XMP 旁车文件失败：%1").arg(out.errorString());
        return res;
    }

    res.newSnapshot = captureXmpSnapshot(res.sidecarPath);
    res.status = XmpWriteStatus::Ok;
    return res;
}

}  // namespace janus::core
