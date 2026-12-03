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
            if (!stack.isEmpty() && !xr.isWhitespace()) {
                auto node = std::make_unique<XmlNode>();
                node->kind = XmlNode::Kind::Text;
                node->text = xr.text().toString();
                stack.back()->children.push_back(std::move(node));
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

QString sanitizeXml10(const QString& input) {
    QString out;
    out.reserve(input.size());
    const qsizetype n = input.size();
    for (qsizetype i = 0; i < n; ++i) {
        const ushort u = input.at(i).unicode();
        if (QChar::isHighSurrogate(u)) {
            if (i + 1 < n && QChar::isLowSurrogate(input.at(i + 1).unicode())) {
                out.append(input.at(i));
                out.append(input.at(i + 1));
                ++i;
            }
            continue;
        }
        if (QChar::isLowSurrogate(u)) continue;
        if ((u < 0x20 && u != 0x09 && u != 0x0A && u != 0x0D) || u == 0xFFFE || u == 0xFFFF)
            continue;
        out.append(QChar(u));
    }
    return out;
}

void writeNode(QXmlStreamWriter& xw, const XmlNode& node) {
    switch (node.kind) {
    case XmlNode::Kind::Text:
        xw.writeCharacters(sanitizeXml10(node.text));
        return;
    case XmlNode::Kind::Comment:
        xw.writeComment(sanitizeXml10(node.text));
        return;
    case XmlNode::Kind::PI:
        xw.writeProcessingInstruction(node.piTarget, sanitizeXml10(node.text));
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
            xw.writeAttribute(QStringLiteral("xmlns"), sanitizeXml10(nd.nsUri));
        else
            xw.writeAttribute(QStringLiteral("xmlns:") + nd.prefix, sanitizeXml10(nd.nsUri));
    }
    for (const auto& a : node.attrs) {
        const QString aqname = a.prefix.isEmpty()
            ? a.localName
            : a.prefix + QLatin1Char(':') + a.localName;
        xw.writeAttribute(aqname, sanitizeXml10(a.value));
    }
    for (const auto& ch : node.children) writeNode(xw, *ch);
    xw.writeEndElement();
}

bool serializeXmlDocument(const XmlDoc& doc, QByteArray& out) {
    out.clear();
    QBuffer buf(&out);
    if (!buf.open(QIODevice::WriteOnly)) return false;
    QXmlStreamWriter xw(&buf);
    xw.setAutoFormatting(true);
    xw.setAutoFormattingIndent(2);
    xw.writeStartDocument(QStringLiteral("1.0"));
    for (const auto& node : doc.topNodes) writeNode(xw, *node);
    xw.writeEndDocument();
    return !xw.hasError();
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

void writeAltText(XmlNode* desc, const QString& rdfPfx, const QString& uri, const QString& pfx,
                  const QString& local, const QString& text) {
    const QString cleaned = sanitizeXml10(text).trimmed();
    XmlNode* existingField = desc->findChild(uri, local);
    XmlNode* existingAlt = existingField ? existingField->findChild(kNsRdf, QStringLiteral("Alt")) : nullptr;

    if (existingAlt) {
        // Preserve non-x-default xml:lang variants while updating or removing x-default.
        existingAlt->children.erase(
            std::remove_if(existingAlt->children.begin(), existingAlt->children.end(),
                           [](const std::unique_ptr<XmlNode>& ch) {
                               if (ch->kind != XmlNode::Kind::Element || ch->nsUri != kNsRdf
                                   || ch->localName != QLatin1String("li"))
                                   return false;
                               const XmlAttr* lang = ch->findAttr(kNsXml, QStringLiteral("lang"));
                               return !lang || lang->value == QLatin1String("x-default");
                           }),
            existingAlt->children.end());
        if (!cleaned.isEmpty()) {
            auto li = makeElement(kNsRdf, rdfPfx, QStringLiteral("li"));
            li->setAttr(kNsXml, QStringLiteral("xml"), QStringLiteral("lang"), QStringLiteral("x-default"));
            li->children.push_back(makeText(cleaned));
            existingAlt->children.insert(existingAlt->children.begin(), std::move(li));
        }
        bool anyLi = false;
        for (const auto& ch : existingAlt->children) {
            if (ch->kind == XmlNode::Kind::Element && ch->nsUri == kNsRdf
                && ch->localName == QLatin1String("li")) {
                anyLi = true;
                break;
            }
        }
        if (!anyLi) desc->removeChildren(uri, local);
        return;
    }

    desc->removeChildren(uri, local);
    if (cleaned.isEmpty()) return;
    auto field = makeElement(uri, pfx, local);
    auto alt = makeElement(kNsRdf, rdfPfx, QStringLiteral("Alt"));
    auto li = makeElement(kNsRdf, rdfPfx, QStringLiteral("li"));
    li->setAttr(kNsXml, QStringLiteral("xml"), QStringLiteral("lang"), QStringLiteral("x-default"));
    li->children.push_back(makeText(cleaned));
    alt->children.push_back(std::move(li));
    field->children.push_back(std::move(alt));
    desc->children.push_back(std::move(field));
}

void writeBagList(XmlNode* desc, const QString& rdfPfx, const QString& uri, const QString& pfx,
                  const QString& local, const QStringList& values) {
    desc->removeChildren(uri, local);
    QStringList dedup;
    for (const QString& raw : values) {
        const QString s = sanitizeXml10(raw).trimmed();
        if (!s.isEmpty() && !dedup.contains(s)) dedup.push_back(s);
    }
    if (dedup.isEmpty()) return;
    auto field = makeElement(uri, pfx, local);
    auto bag = makeElement(kNsRdf, rdfPfx, QStringLiteral("Bag"));
    for (const QString& item : dedup) {
        auto li = makeElement(kNsRdf, rdfPfx, QStringLiteral("li"));
        li->children.push_back(makeText(item));
        bag->children.push_back(std::move(li));
    }
    field->children.push_back(std::move(bag));
    desc->children.push_back(std::move(field));
}

struct ManagedPrefixes {
    QString rdf;
    QString xmp;
    QString dc;
    QString lr;
};

QString resolveOrDeclarePrefix(const QVector<const XmlNode*>& scopeChain, XmlNode* declTarget,
                               const QString& uri, const QString& preferred) {
    // Walk from innermost to outermost scope to find an active prefix bound to uri
    // that isn't shadowed by a different URI in a closer ancestor.
    for (int i = int(scopeChain.size()) - 1; i >= 0; --i) {
        const XmlNode* n = scopeChain.at(i);
        if (!n) continue;
        for (const auto& d : n->nsDecls) {
            if (d.nsUri == uri && !d.prefix.isEmpty()) {
                bool shadowed = false;
                for (int j = i + 1; j < int(scopeChain.size()); ++j) {
                    const XmlNode* inner = scopeChain.at(j);
                    if (!inner) continue;
                    for (const auto& innerDecl : inner->nsDecls) {
                        if (innerDecl.prefix == d.prefix && innerDecl.nsUri != uri) {
                            shadowed = true;
                            break;
                        }
                    }
                    if (shadowed) break;
                }
                if (!shadowed) return d.prefix;
            }
        }
    }

    auto prefixInUse = [&](const QString& cand) {
        for (const XmlNode* n : scopeChain) {
            if (!n) continue;
            for (const auto& d : n->nsDecls) {
                if (d.prefix == cand) return true;
            }
        }
        for (const auto& d : declTarget->nsDecls) {
            if (d.prefix == cand) return true;
        }
        return false;
    };
    QString chosen = preferred;
    int suffix = 1;
    while (prefixInUse(chosen)) {
        chosen = preferred + QString::number(suffix++);
    }
    declTarget->nsDecls.push_back({chosen, uri});
    return chosen;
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

bool collectPathToNode(const XmlNode* cur, const XmlNode* target, QVector<const XmlNode*>& path) {
    if (!cur) return false;
    path.push_back(cur);
    if (cur == target) return true;
    for (const auto& ch : cur->children) {
        if (ch->kind == XmlNode::Kind::Element && collectPathToNode(ch.get(), target, path))
            return true;
    }
    path.pop_back();
    return false;
}

const XmlNode* findRdfNode(const XmlDoc& doc) {
    if (!doc.rootElement) return nullptr;
    return (doc.rootElement->nsUri == kNsRdf && doc.rootElement->localName == QLatin1String("RDF"))
        ? doc.rootElement
        : doc.rootElement->findDescendant(kNsRdf, QStringLiteral("RDF"));
}

XmlNode* findRdfNodeMut(XmlDoc& doc) {
    return const_cast<XmlNode*>(findRdfNode(doc));
}

XmlNode* ensureDescriptionNode(XmlDoc& doc, XmlNode** rdfOut, ManagedPrefixes& pfxOut) {
    if (!doc.rootElement) return nullptr;
    XmlNode* rdf = findRdfNodeMut(doc);
    if (!rdf) {
        auto newRdf = makeElement(kNsRdf, QStringLiteral("rdf"), QStringLiteral("RDF"));
        newRdf->ensureNsDecl(QStringLiteral("rdf"), kNsRdf);
        rdf = newRdf.get();
        doc.rootElement->children.push_back(std::move(newRdf));
    }
    XmlNode* desc = rdf->findChild(kNsRdf, QStringLiteral("Description"));
    if (!desc) {
        QVector<const XmlNode*> rdfChain;
        collectPathToNode(doc.rootElement, rdf, rdfChain);
        const QString rdfPfx = resolveOrDeclarePrefix(rdfChain, rdf, kNsRdf, QStringLiteral("rdf"));
        auto newDesc = makeElement(kNsRdf, rdfPfx, QStringLiteral("Description"));
        newDesc->setAttr(kNsRdf, rdfPfx, QStringLiteral("about"), QString());
        desc = newDesc.get();
        rdf->children.push_back(std::move(newDesc));
    }
    if (rdfOut) *rdfOut = rdf;
    QVector<const XmlNode*> descChain;
    collectPathToNode(doc.rootElement, desc, descChain);
    pfxOut.rdf = resolveOrDeclarePrefix(descChain, desc, kNsRdf, QStringLiteral("rdf"));
    pfxOut.xmp = resolveOrDeclarePrefix(descChain, desc, kNsXmp, QStringLiteral("xmp"));
    pfxOut.dc  = resolveOrDeclarePrefix(descChain, desc, kNsDc,  QStringLiteral("dc"));
    pfxOut.lr  = resolveOrDeclarePrefix(descChain, desc, kNsLr,  QStringLiteral("lr"));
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

XmpSnapshot makeXmpSnapshot(const QFileInfo& fi, const QByteArray& bytes) {
    XmpSnapshot snap;
    snap.existed = true;
    snap.mtimeMs = fi.lastModified().toMSecsSinceEpoch();
    snap.size = bytes.size();
    snap.sha256 = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    return snap;
}

enum class SidecarReadOutcome {
    Ok,
    NotFound,
    NotRegularFile,
    TooLarge,
    OpenFailed,
};

struct BoundedSidecarRead {
    SidecarReadOutcome outcome = SidecarReadOutcome::NotFound;
    QByteArray         bytes;
    XmpSnapshot        snapshot;
    QString            openError;
};

BoundedSidecarRead readBoundedSidecar(const QString& sidecarPath) {
    BoundedSidecarRead out;
    if (sidecarPath.isEmpty()) return out;
    const QFileInfo fi(sidecarPath);
    if (!fi.exists()) return out;
    if (!fi.isFile()) {
        out.outcome = SidecarReadOutcome::NotRegularFile;
        return out;
    }
    if (fi.size() > kMaxSidecarBytes) {
        out.outcome = SidecarReadOutcome::TooLarge;
        return out;
    }
    QFile f(sidecarPath);
    if (!f.open(QIODevice::ReadOnly)) {
        out.outcome = SidecarReadOutcome::OpenFailed;
        out.openError = f.errorString();
        return out;
    }
    QByteArray bytes = f.read(kMaxSidecarBytes + 1);
    if (bytes.size() > kMaxSidecarBytes) {
        out.outcome = SidecarReadOutcome::TooLarge;
        return out;
    }
    out.outcome = SidecarReadOutcome::Ok;
    out.bytes = std::move(bytes);
    out.snapshot = makeXmpSnapshot(fi, out.bytes);
    return out;
}

bool populateMetadataFromXmpDoc(const XmlDoc& doc, XmpMetadata& outMeta, QString& errorOut) {
    const XmlNode* rdf = findRdfNode(doc);
    QVector<const XmlNode*> descriptions;
    if (rdf) {
        for (const auto& ch : rdf->children) {
            if (ch->kind == XmlNode::Kind::Element && ch->nsUri == kNsRdf
                && ch->localName == QLatin1String("Description")) {
                descriptions.push_back(ch.get());
            }
        }
    }
    if (descriptions.isEmpty()) {
        errorOut = qtTrId("XMP 文件缺少 rdf:Description 节点。");
        return false;
    }

    bool ratingFound = false;
    for (const XmlNode* desc : descriptions) {
        if (!ratingFound) {
            QString ratingStr;
            if (const XmlAttr* rAttr = desc->findAttr(kNsXmp, QStringLiteral("Rating"))) {
                ratingStr = rAttr->value.trimmed();
            } else if (const XmlNode* rChild = desc->findChild(kNsXmp, QStringLiteral("Rating"))) {
                ratingStr = rChild->combinedText().trimmed();
            }
            if (!ratingStr.isEmpty()) {
                bool ok = false;
                const int val = ratingStr.toInt(&ok);
                if (ok) {
                    outMeta.rating = std::clamp(val, 0, 5);
                    ratingFound = true;
                }
            }
        }
        if (outMeta.title.isEmpty())
            outMeta.title = readAltText(desc, kNsDc, QStringLiteral("title"));
        if (outMeta.description.isEmpty())
            outMeta.description = readAltText(desc, kNsDc, QStringLiteral("description"));
        for (const QString& kw : readBagList(desc, kNsDc, QStringLiteral("subject")))
            if (!outMeta.keywords.contains(kw)) outMeta.keywords.push_back(kw);
        for (const QString& hkw : readBagList(desc, kNsLr, QStringLiteral("hierarchicalSubject")))
            if (!outMeta.hierarchicalKeywords.contains(hkw))
                outMeta.hierarchicalKeywords.push_back(hkw);
    }
    return true;
}

bool applyMetadataToXmpDoc(XmlDoc& doc, const XmpMetadata& metadata, QString& errorOut) {
    XmlNode* rdf = nullptr;
    ManagedPrefixes pfx;
    XmlNode* desc = ensureDescriptionNode(doc, &rdf, pfx);
    if (!desc) {
        errorOut = qtTrId("无法构造 XMP rdf:Description 节点。");
        return false;
    }

    // Clear stale copies of managed fields from secondary rdf:Description blocks
    // while keeping all unknown properties (crs:*, exif:*, etc.) intact.
    if (rdf) {
        for (auto& ch : rdf->children) {
            if (ch.get() == desc || ch->kind != XmlNode::Kind::Element
                || ch->nsUri != kNsRdf || ch->localName != QLatin1String("Description"))
                continue;
            ch->removeAttr(kNsXmp, QStringLiteral("Rating"));
            ch->removeChildren(kNsXmp, QStringLiteral("Rating"));
            ch->removeChildren(kNsDc, QStringLiteral("title"));
            ch->removeChildren(kNsDc, QStringLiteral("description"));
            ch->removeChildren(kNsDc, QStringLiteral("subject"));
            ch->removeChildren(kNsLr, QStringLiteral("hierarchicalSubject"));
        }
    }

    // Update rating cleanly (remove child element if present so attribute is single source of truth).
    desc->removeChildren(kNsXmp, QStringLiteral("Rating"));
    const int clampedRating = std::clamp(metadata.rating, 0, 5);
    desc->setAttr(kNsXmp, pfx.xmp, QStringLiteral("Rating"),
                  QString::number(clampedRating));

    writeAltText(desc, pfx.rdf, kNsDc, pfx.dc, QStringLiteral("title"), metadata.title);
    writeAltText(desc, pfx.rdf, kNsDc, pfx.dc, QStringLiteral("description"), metadata.description);

    // Keep dc:subject in sync with both flat keywords and leaf segments of hierarchical keywords.
    QStringList flatSubjects;
    for (const QString& kw : metadata.keywords) {
        const QString s = sanitizeXml10(kw).trimmed();
        if (!s.isEmpty() && !flatSubjects.contains(s)) flatSubjects.push_back(s);
    }
    QStringList hierClean;
    for (const QString& h : metadata.hierarchicalKeywords) {
        QStringList segs;
        for (const QString& rawSeg : sanitizeXml10(h).split(QLatin1Char('|'), Qt::SkipEmptyParts)) {
            const QString seg = rawSeg.trimmed();
            if (!seg.isEmpty()) segs.push_back(seg);
        }
        if (segs.isEmpty()) continue;
        const QString joined = segs.join(QLatin1Char('|'));
        if (!hierClean.contains(joined)) hierClean.push_back(joined);
        const QString leaf = segs.last();
        if (!flatSubjects.contains(leaf)) flatSubjects.push_back(leaf);
    }

    writeBagList(desc, pfx.rdf, kNsDc, pfx.dc, QStringLiteral("subject"), flatSubjects);
    writeBagList(desc, pfx.rdf, kNsLr, pfx.lr, QStringLiteral("hierarchicalSubject"), hierClean);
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
    const BoundedSidecarRead rd = readBoundedSidecar(sidecarPath);
    switch (rd.outcome) {
    case SidecarReadOutcome::Ok:
        return rd.snapshot;
    case SidecarReadOutcome::NotFound:
        return {};
    case SidecarReadOutcome::NotRegularFile:
        if (errorOut) *errorOut = qtTrId("XMP 目标路径不是普通文件。");
        return {};
    case SidecarReadOutcome::TooLarge:
        if (errorOut) *errorOut = qtTrId("XMP 文件超过大小限制（4 MB）。");
        return {};
    case SidecarReadOutcome::OpenFailed:
        if (errorOut) *errorOut = qtTrId("无法读取 XMP 文件：%1").arg(rd.openError);
        return {};
    }
    return {};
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
    const BoundedSidecarRead rd = readBoundedSidecar(res.sidecarPath);
    switch (rd.outcome) {
    case SidecarReadOutcome::NotFound:
        res.status = XmpReadStatus::NotFound;
        res.snapshot.existed = false;
        return res;
    case SidecarReadOutcome::NotRegularFile:
        res.status = XmpReadStatus::IoError;
        res.error = qtTrId("XMP 旁车路径不是普通文件。");
        return res;
    case SidecarReadOutcome::TooLarge:
        res.status = XmpReadStatus::IoError;
        res.error = qtTrId("XMP 旁车文件过大（超过 4 MB）。");
        return res;
    case SidecarReadOutcome::OpenFailed:
        res.status = XmpReadStatus::IoError;
        res.error = qtTrId("无法打开 XMP 文件：%1").arg(rd.openError);
        return res;
    case SidecarReadOutcome::Ok:
        break;
    }
    res.snapshot = rd.snapshot;

    XmlDoc doc;
    QString parseErr;
    if (!parseXmlDocument(rd.bytes, doc, parseErr)
        || !populateMetadataFromXmpDoc(doc, res.metadata, parseErr)) {
        res.status = XmpReadStatus::ParseError;
        res.error = parseErr;
        return res;
    }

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

    // Single bounded read for both conflict snapshot verification and DOM parsing.
    const BoundedSidecarRead rd = readBoundedSidecar(res.sidecarPath);
    switch (rd.outcome) {
    case SidecarReadOutcome::NotRegularFile:
        res.status = XmpWriteStatus::IoError;
        res.error = qtTrId("XMP 目标路径不是普通文件。");
        return res;
    case SidecarReadOutcome::OpenFailed:
        res.status = XmpWriteStatus::IoError;
        res.error = qtTrId("无法读取现有 XMP 文件：%1").arg(rd.openError);
        return res;
    case SidecarReadOutcome::TooLarge:
        res.status = XmpWriteStatus::IoError;
        res.error = qtTrId("XMP 文件超过大小限制（4 MB）。");
        return res;
    case SidecarReadOutcome::NotFound:
    case SidecarReadOutcome::Ok:
        break;
    }
    const XmpSnapshot& current = rd.snapshot;

    if (policy == XmpWritePolicy::CheckConflict && !expectedSnapshot.matches(current)) {
        res.status = XmpWriteStatus::Conflict;
        res.error = qtTrId("XMP 文件已被外部程序修改，请选择覆盖或重新加载外部版本。");
        return res;
    }

    XmlDoc doc;
    if (current.existed) {
        QString parseErr;
        if (!parseXmlDocument(rd.bytes, doc, parseErr)) {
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

    QString applyErr;
    if (!applyMetadataToXmpDoc(doc, metadata, applyErr)) {
        res.status = XmpWriteStatus::ParseError;
        res.error = applyErr;
        return res;
    }

    QByteArray payload;
    if (!serializeXmlDocument(doc, payload)) {
        res.status = XmpWriteStatus::ParseError;
        res.error = qtTrId("序列化 XMP XML 失败。");
        return res;
    }
    QSaveFile out(res.sidecarPath);
    if (!out.open(QIODevice::WriteOnly) || out.write(payload) != payload.size() || !out.commit()) {
        out.cancelWriting();
        res.status = XmpWriteStatus::IoError;
        res.error = qtTrId("原子写入 XMP 旁车文件失败：%1").arg(out.errorString());
        return res;
    }

    res.newSnapshot = makeXmpSnapshot(QFileInfo(res.sidecarPath), payload);
    res.status = XmpWriteStatus::Ok;
    return res;
}

}  // namespace janus::core
