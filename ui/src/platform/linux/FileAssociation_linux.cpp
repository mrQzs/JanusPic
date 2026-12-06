#include "UiShellBackend.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QLocale>
#include <QMimeDatabase>
#include <QProcess>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <QTextStream>

namespace janus::ui::platform {
namespace {

constexpr const char* kDesktopFileId = "com.janus.JanusPic.desktop";

QString toQ(std::string_view sv) {
    return QString::fromUtf8(sv.data(), qsizetype(sv.size()));
}

std::string toStd(const QString& s) {
    const QByteArray utf8 = s.toUtf8();
    return std::string(utf8.constData(), size_t(utf8.size()));
}

QString normalizeExt(std::string_view raw) {
    QString e = toQ(raw).trimmed().toLower();
    while (e.startsWith(QLatin1Char('.'))) e.remove(0, 1);
    return e;
}

QString mimeForExtension(const QString& ext) {
    if (ext.isEmpty()) return {};
    static const QHash<QString, QString> kKnownMimes = {
        {QStringLiteral("jpg"),  QStringLiteral("image/jpeg")},
        {QStringLiteral("jpeg"), QStringLiteral("image/jpeg")},
        {QStringLiteral("png"),  QStringLiteral("image/png")},
        {QStringLiteral("gif"),  QStringLiteral("image/gif")},
        {QStringLiteral("bmp"),  QStringLiteral("image/bmp")},
        {QStringLiteral("webp"), QStringLiteral("image/webp")},
        {QStringLiteral("tif"),  QStringLiteral("image/tiff")},
        {QStringLiteral("tiff"), QStringLiteral("image/tiff")},
        {QStringLiteral("svg"),  QStringLiteral("image/svg+xml")},
        {QStringLiteral("svgz"), QStringLiteral("image/svg+xml")},
        {QStringLiteral("ico"),  QStringLiteral("image/x-icon")},
        {QStringLiteral("heic"), QStringLiteral("image/heic")},
        {QStringLiteral("heif"), QStringLiteral("image/heif")},
        {QStringLiteral("avif"), QStringLiteral("image/avif")},
        {QStringLiteral("jxl"),  QStringLiteral("image/jxl")},
        {QStringLiteral("exr"),  QStringLiteral("image/x-exr")},
        {QStringLiteral("psd"),  QStringLiteral("image/vnd.adobe.photoshop")},
        {QStringLiteral("psb"),  QStringLiteral("image/vnd.adobe.photoshop")},
        {QStringLiteral("tga"),  QStringLiteral("image/x-tga")},
        {QStringLiteral("dds"),  QStringLiteral("image/vnd-ms.dds")},
        {QStringLiteral("arw"),  QStringLiteral("image/x-sony-arw")},
        {QStringLiteral("cr2"),  QStringLiteral("image/x-canon-cr2")},
        {QStringLiteral("cr3"),  QStringLiteral("image/x-canon-cr3")},
        {QStringLiteral("nef"),  QStringLiteral("image/x-nikon-nef")},
        {QStringLiteral("dng"),  QStringLiteral("image/x-adobe-dng")},
        {QStringLiteral("raf"),  QStringLiteral("image/x-fuji-raf")},
        {QStringLiteral("orf"),  QStringLiteral("image/x-olympus-orf")},
        {QStringLiteral("rw2"),  QStringLiteral("image/x-panasonic-rw2")},
    };
    if (auto it = kKnownMimes.constFind(ext); it != kKnownMimes.constEnd()) {
        return *it;
    }
    const QMimeDatabase db;
    const QMimeType mt = db.mimeTypeForFile(QStringLiteral("probe.") + ext, QMimeDatabase::MatchExtension);
    if (mt.isValid() && !mt.isDefault()) {
        return mt.name();
    }
    return {};
}

bool isCustomXdgRoot(std::string_view scopeRoot, QString& outRoot) {
    const QString s = toQ(scopeRoot).trimmed();
    if (s.isEmpty() || s.startsWith(QLatin1String("HKEY_"), Qt::CaseInsensitive)) {
        return false;
    }
    if (s.startsWith(QLatin1Char('/'))) {
        outRoot = s;
        return true;
    }
    return false;
}

QString xdgConfigHome(std::string_view scopeRoot = {}) {
    QString custom;
    if (isCustomXdgRoot(scopeRoot, custom)) {
        return QDir(custom).filePath(QStringLiteral("config"));
    }
    QString dir = qEnvironmentVariable("XDG_CONFIG_HOME").trimmed();
    if (dir.isEmpty()) dir = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    if (dir.isEmpty()) dir = QDir::home().filePath(QStringLiteral(".config"));
    return dir;
}

QString xdgDataHome(std::string_view scopeRoot = {}) {
    QString custom;
    if (isCustomXdgRoot(scopeRoot, custom)) {
        return QDir(custom).filePath(QStringLiteral("data"));
    }
    QString dir = qEnvironmentVariable("XDG_DATA_HOME").trimmed();
    if (dir.isEmpty()) dir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (dir.isEmpty()) dir = QDir::home().filePath(QStringLiteral(".local/share"));
    return dir;
}

QStringList applicationSearchDirs(std::string_view scopeRoot = {}) {
    QStringList dirs;
    dirs << QDir(xdgDataHome(scopeRoot)).filePath(QStringLiteral("applications"));
    QString custom;
    if (!isCustomXdgRoot(scopeRoot, custom)) {
        const QString envDirs = qEnvironmentVariable("XDG_DATA_DIRS");
        const QStringList parts = envDirs.isEmpty()
            ? QStringList{QStringLiteral("/usr/local/share"), QStringLiteral("/usr/share")}
            : envDirs.split(QLatin1Char(':'), Qt::SkipEmptyParts);
        for (const QString& p : parts) {
            dirs << QDir(p).filePath(QStringLiteral("applications"));
        }
    }
    return dirs;
}

QStringList mimeappsSearchFiles(std::string_view scopeRoot = {}) {
    QStringList files;
    const QString cfg = xdgConfigHome(scopeRoot);
    const QString desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toLower();
    if (!desktop.isEmpty()) {
        const QStringList desktopParts = desktop.split(QLatin1Char(':'), Qt::SkipEmptyParts);
        for (const QString& d : desktopParts) {
            files << QDir(cfg).filePath(QStringLiteral("%1-mimeapps.list").arg(d));
        }
    }
    files << QDir(cfg).filePath(QStringLiteral("mimeapps.list"));
    files << QDir(xdgDataHome(scopeRoot)).filePath(QStringLiteral("applications/mimeapps.list"));
    QString custom;
    if (!isCustomXdgRoot(scopeRoot, custom)) {
        const QString envDirs = qEnvironmentVariable("XDG_DATA_DIRS");
        const QStringList parts = envDirs.isEmpty()
            ? QStringList{QStringLiteral("/usr/local/share"), QStringLiteral("/usr/share")}
            : envDirs.split(QLatin1Char(':'), Qt::SkipEmptyParts);
        for (const QString& p : parts) {
            files << QDir(p).filePath(QStringLiteral("applications/mimeapps.list"));
            files << QDir(p).filePath(QStringLiteral("applications/defaults.list"));
        }
    }
    return files;
}

struct MimeappsIni {
    QStringList orderSections;
    QHash<QString, QList<QPair<QString, QString>>> entries;
};

MimeappsIni parseMimeappsFile(const QString& path) {
    MimeappsIni ini;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return ini;
    QString section;
    while (!f.atEnd()) {
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')) || line.startsWith(QLatin1Char(';'))) {
            continue;
        }
        if (line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))) {
            section = line.mid(1, line.size() - 2).trimmed();
            if (!ini.orderSections.contains(section)) ini.orderSections.append(section);
            continue;
        }
        if (section.isEmpty()) continue;
        const qsizetype eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0) continue;
        const QString key = line.left(eq).trimmed();
        const QString val = line.mid(eq + 1).trimmed();
        ini.entries[section].append({key, val});
    }
    return ini;
}

bool writeMimeappsFile(const QString& path, const MimeappsIni& ini) {
    const QFileInfo fi(path);
    if (!QDir().mkpath(fi.absolutePath())) return false;
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QTextStream ts(&out);
    for (int s = 0; s < ini.orderSections.size(); ++s) {
        const QString& sec = ini.orderSections.at(s);
        const auto list = ini.entries.value(sec);
        if (list.isEmpty()) continue;
        if (s > 0) ts << "\n";
        ts << "[" << sec << "]\n";
        for (const auto& kv : list) {
            ts << kv.first << "=" << kv.second << "\n";
        }
    }
    ts.flush();
    return out.commit();
}

void setMimeappsKey(MimeappsIni& ini, const QString& section, const QString& key, const QString& value) {
    if (!ini.orderSections.contains(section)) ini.orderSections.append(section);
    auto& list = ini.entries[section];
    for (auto& kv : list) {
        if (kv.first == key) {
            kv.second = value;
            return;
        }
    }
    list.append({key, value});
}

void removeDesktopFromMimeappsKey(MimeappsIni& ini, const QString& section,
                                 const QString& key, const QString& desktopId) {
    if (!ini.entries.contains(section)) return;
    auto& list = ini.entries[section];
    for (int i = list.size() - 1; i >= 0; --i) {
        if (list.at(i).first != key) continue;
        QStringList ids = list.at(i).second.split(QLatin1Char(';'), Qt::SkipEmptyParts);
        ids.removeAll(desktopId);
        if (ids.isEmpty()) {
            list.removeAt(i);
        } else {
            list[i].second = ids.join(QLatin1Char(';')) + QLatin1Char(';');
        }
    }
}

QString lookupDefaultDesktopId(const QString& mime, std::string_view scopeRoot = {}) {
    if (mime.isEmpty()) return {};
    for (const QString& path : mimeappsSearchFiles(scopeRoot)) {
        if (!QFileInfo::exists(path)) continue;
        const MimeappsIni ini = parseMimeappsFile(path);
        for (const QString& sec : {QStringLiteral("Default Applications"),
                                   QStringLiteral("Added Associations")}) {
            const auto& rows = ini.entries.value(sec);
            for (const auto& kv : rows) {
                if (kv.first == mime) {
                    const QStringList ids = kv.second.split(QLatin1Char(';'), Qt::SkipEmptyParts);
                    if (!ids.isEmpty()) return ids.first().trimmed();
                }
            }
        }
    }
    QString custom;
    if (!isCustomXdgRoot(scopeRoot, custom)) {
        const QString xdgMime = QStandardPaths::findExecutable(QStringLiteral("xdg-mime"));
        if (!xdgMime.isEmpty()) {
            QProcess proc;
            proc.start(xdgMime, {QStringLiteral("query"), QStringLiteral("default"), mime});
            if (proc.waitForFinished(1500) && proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0) {
                const QString out = QString::fromUtf8(proc.readAllStandardOutput()).trimmed();
                if (!out.isEmpty()) return out;
            }
        }
    }
    return {};
}

QString findDesktopFilePath(const QString& desktopId, std::string_view scopeRoot = {}) {
    if (desktopId.isEmpty()) return {};
    for (const QString& dir : applicationSearchDirs(scopeRoot)) {
        const QString candidate = QDir(dir).filePath(desktopId);
        if (QFileInfo(candidate).isFile()) return candidate;
        const QString flat = QString(desktopId).replace(QLatin1Char('-'), QLatin1Char('/'));
        const QString subCandidate = QDir(dir).filePath(flat);
        if (QFileInfo(subCandidate).isFile()) return subCandidate;
    }
    return {};
}

struct DesktopMetadata {
    QString name;
    QString execLine;
    QString progId;
};

DesktopMetadata parseDesktopMetadata(const QString& path) {
    DesktopMetadata meta;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return meta;

    const QString localeFull = QLocale::system().name();          // e.g. zh_CN
    const QString localeLang = localeFull.section(QLatin1Char('_'), 0, 0);
    const QString keyFull = QStringLiteral("Name[%1]").arg(localeFull);
    const QString keyLang = QStringLiteral("Name[%1]").arg(localeLang);

    QString nameFallback;
    QString nameLang;
    QString nameFull;

    bool inDesktopEntry = false;
    while (!f.atEnd()) {
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
        if (line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))) {
            inDesktopEntry = (line == QLatin1String("[Desktop Entry]"));
            continue;
        }
        if (!inDesktopEntry) continue;
        const qsizetype eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0) continue;
        const QString key = line.left(eq).trimmed();
        const QString val = line.mid(eq + 1).trimmed();
        if (key == keyFull) nameFull = val;
        else if (key == keyLang) nameLang = val;
        else if (key == QLatin1String("Name")) nameFallback = val;
        else if (key == QLatin1String("Exec")) meta.execLine = val;
        else if (key == QLatin1String("X-JanusPic-ProgId")) meta.progId = val;
    }
    meta.name = !nameFull.isEmpty() ? nameFull : (!nameLang.isEmpty() ? nameLang : nameFallback);
    return meta;
}

QString extractExecBinary(const QString& execLine) {
    const QString trimmed = execLine.trimmed();
    if (trimmed.isEmpty()) return {};
    if (trimmed.startsWith(QLatin1Char('"'))) {
        const qsizetype end = trimmed.indexOf(QLatin1Char('"'), 1);
        return end > 1 ? trimmed.mid(1, end - 1) : QString();
    }
    return trimmed.section(QLatin1Char(' '), 0, 0);
}

bool isOurDesktopId(const QString& desktopId) {
    return desktopId.compare(QLatin1String(kDesktopFileId), Qt::CaseInsensitive) == 0
        || desktopId.compare(QStringLiteral("januspic.desktop"), Qt::CaseInsensitive) == 0;
}

class LinuxFileAssociationService final : public janus::spi::IFileAssociationService {
public:
    bool canMutateAtRuntime() const noexcept override {
        return true;
    }

    std::string queryDefaultAppName(std::string_view extension) const override {
        const QString mime = mimeForExtension(normalizeExt(extension));
        if (mime.isEmpty()) return {};
        const QString desktopId = lookupDefaultDesktopId(mime);
        if (desktopId.isEmpty()) return {};
        const QString desktopPath = findDesktopFilePath(desktopId);
        if (!desktopPath.isEmpty()) {
            const DesktopMetadata meta = parseDesktopMetadata(desktopPath);
            if (!meta.name.isEmpty()) return toStd(meta.name);
        }
        QString fallback = desktopId;
        if (fallback.endsWith(QStringLiteral(".desktop"), Qt::CaseInsensitive)) {
            fallback.chop(8);
        }
        return toStd(fallback);
    }

    bool isRegisteredDefault(std::string_view extension) const override {
        const QString mime = mimeForExtension(normalizeExt(extension));
        if (mime.isEmpty()) return false;
        return isOurDesktopId(lookupDefaultDesktopId(mime));
    }

    std::vector<std::string> registeredExtensions(
        std::string_view progId,
        const std::vector<std::string>& allExtensions,
        std::string_view scopeRoot) const override {
        const QString sr = toQ(scopeRoot).trimmed();
        if (!sr.isEmpty() && !sr.startsWith(QLatin1Char('/'))
            && !sr.startsWith(QLatin1String("HKEY_CURRENT_USER\\Software"), Qt::CaseInsensitive)) {
            return {};
        }
        const QString desktopPath = QDir(xdgDataHome(scopeRoot))
            .filePath(QStringLiteral("applications/%1").arg(QLatin1String(kDesktopFileId)));
        if (!QFileInfo(desktopPath).isFile()) {
            return {};
        }
        const DesktopMetadata meta = parseDesktopMetadata(desktopPath);
        if (extractExecBinary(meta.execLine).isEmpty()) {
            return {};
        }
        if (!progId.empty() && !meta.progId.isEmpty() && meta.progId != toQ(progId)) {
            return {};
        }

        const QString mimeappsPath = QDir(xdgConfigHome(scopeRoot)).filePath(QStringLiteral("mimeapps.list"));
        const MimeappsIni ini = parseMimeappsFile(mimeappsPath);

        std::vector<std::string> out;
        for (const std::string& rawExt : allExtensions) {
            const QString mime = mimeForExtension(normalizeExt(rawExt));
            if (mime.isEmpty()) continue;
            for (const auto& kv : ini.entries.value(QStringLiteral("Default Applications"))) {
                if (kv.first == mime && isOurDesktopId(kv.second.section(QLatin1Char(';'), 0, 0).trimmed())) {
                    out.push_back(rawExt);
                    break;
                }
            }
        }
        return out;
    }

    std::string registeredExecutablePath(std::string_view /*progId*/,
                                         std::string_view scopeRoot) const override {
        const QString desktopPath = QDir(xdgDataHome(scopeRoot))
            .filePath(QStringLiteral("applications/%1").arg(QLatin1String(kDesktopFileId)));
        if (!QFileInfo(desktopPath).isFile()) return {};
        return toStd(extractExecBinary(parseDesktopMetadata(desktopPath).execLine));
    }

    bool registerExtensions(std::string_view progId,
                            std::string_view /*typeDisplayName*/,
                            std::string_view appDescription,
                            const std::vector<std::string>& selectedExtensions,
                            const std::vector<std::string>& allExtensions,
                            std::string_view exePath,
                            std::string_view scopeRoot) override {
        const QString appsDir = QDir(xdgDataHome(scopeRoot)).filePath(QStringLiteral("applications"));
        if (!QDir().mkpath(appsDir)) return false;

        QStringList selectedMimes;
        QSet<QString> selectedMimeSet;
        for (const std::string& raw : selectedExtensions) {
            const QString mime = mimeForExtension(normalizeExt(raw));
            if (!mime.isEmpty() && !selectedMimeSet.contains(mime)) {
                selectedMimeSet.insert(mime);
                selectedMimes.append(mime);
            }
        }
        QSet<QString> allMimeSet;
        for (const std::string& raw : allExtensions) {
            const QString mime = mimeForExtension(normalizeExt(raw));
            if (!mime.isEmpty()) allMimeSet.insert(mime);
        }

        const QString desktopPath = QDir(appsDir).filePath(QLatin1String(kDesktopFileId));
        const QString exe = toQ(exePath).trimmed();
        const QString comment = appDescription.empty()
            ? QStringLiteral("JanusPic Image Viewer")
            : toQ(appDescription);
        {
            QSaveFile df(desktopPath);
            if (!df.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
            QTextStream ts(&df);
            ts << "[Desktop Entry]\n"
               << "Type=Application\n"
               << "Version=1.5\n"
               << "Name=JanusPic\n"
               << "Comment=" << comment << "\n"
               << "Exec=\"" << exe << "\" %F\n"
               << "Icon=com.janus.JanusPic\n"
               << "Terminal=false\n"
               << "Categories=Graphics;Viewer;Photography;\n"
               << "StartupNotify=true\n"
               << "StartupWMClass=com.janus.JanusPic\n";
            if (!selectedMimes.isEmpty()) {
                ts << "MimeType=" << selectedMimes.join(QLatin1Char(';')) << ";\n";
            }
            if (!progId.empty()) {
                ts << "X-JanusPic-ProgId=" << toQ(progId) << "\n";
            }
            ts.flush();
            if (!df.commit()) return false;
        }

        const QString mimeappsPath = QDir(xdgConfigHome(scopeRoot)).filePath(QStringLiteral("mimeapps.list"));
        MimeappsIni ini = parseMimeappsFile(mimeappsPath);
        for (const QString& mime : allMimeSet) {
            if (!selectedMimeSet.contains(mime)) {
                removeDesktopFromMimeappsKey(ini, QStringLiteral("Default Applications"),
                                             mime, QLatin1String(kDesktopFileId));
                removeDesktopFromMimeappsKey(ini, QStringLiteral("Added Associations"),
                                             mime, QLatin1String(kDesktopFileId));
            }
        }
        for (const QString& mime : selectedMimes) {
            setMimeappsKey(ini, QStringLiteral("Default Applications"),
                           mime, QLatin1String(kDesktopFileId));
            setMimeappsKey(ini, QStringLiteral("Added Associations"),
                           mime, QStringLiteral("%1;").arg(QLatin1String(kDesktopFileId)));
        }
        if (!writeMimeappsFile(mimeappsPath, ini)) return false;

        QString custom;
        if (!isCustomXdgRoot(scopeRoot, custom)) {
            const QString updateDb = QStandardPaths::findExecutable(QStringLiteral("update-desktop-database"));
            if (!updateDb.isEmpty()) {
                QProcess::execute(updateDb, {appsDir});
            }
        }

        const MimeappsIni readBack = parseMimeappsFile(mimeappsPath);
        for (const QString& mime : selectedMimes) {
            bool found = false;
            for (const auto& kv : readBack.entries.value(QStringLiteral("Default Applications"))) {
                if (kv.first == mime && isOurDesktopId(kv.second.section(QLatin1Char(';'), 0, 0).trimmed())) {
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        }
        return true;
    }

    bool unregisterAll(std::string_view /*progId*/,
                       const std::vector<std::string>& allExtensions,
                       std::string_view scopeRoot) override {
        const QString mimeappsPath = QDir(xdgConfigHome(scopeRoot)).filePath(QStringLiteral("mimeapps.list"));
        if (QFileInfo::exists(mimeappsPath)) {
            MimeappsIni ini = parseMimeappsFile(mimeappsPath);
            for (const std::string& raw : allExtensions) {
                const QString mime = mimeForExtension(normalizeExt(raw));
                if (mime.isEmpty()) continue;
                removeDesktopFromMimeappsKey(ini, QStringLiteral("Default Applications"),
                                             mime, QLatin1String(kDesktopFileId));
                removeDesktopFromMimeappsKey(ini, QStringLiteral("Added Associations"),
                                             mime, QLatin1String(kDesktopFileId));
            }
            if (!writeMimeappsFile(mimeappsPath, ini)) return false;
        }
        const QString desktopPath = QDir(xdgDataHome(scopeRoot))
            .filePath(QStringLiteral("applications/%1").arg(QLatin1String(kDesktopFileId)));
        if (QFileInfo::exists(desktopPath) && !QFile::remove(desktopPath)) {
            return false;
        }
        return true;
    }
};

}  // namespace

std::shared_ptr<janus::spi::IFileAssociationService> createDefaultFileAssociationService() {
    return std::make_shared<LinuxFileAssociationService>();
}

}  // namespace janus::ui::platform
