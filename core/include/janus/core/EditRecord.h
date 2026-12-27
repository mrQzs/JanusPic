#pragma once

#include "janus/core/janus_core_export.h"

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QImage>
#include <QJsonObject>
#include <QSet>
#include <QString>
#include <QUuid>
#include <QVariantMap>
#include <QVector>

#include <optional>

namespace janus::core {

// B7-T4 可重调的编辑记录(设计见 docs/design/B7-T4-edit-history.md)。
// 一摞按用户操作顺序执行的步骤:参数步骤存操作 id + 完整参数,可回头改;
// 像素步骤存这一步产出的整图(rasterBlob),只能整体撤销。纯数据,无界面、无插件依赖。
struct EditStep {
    enum class Kind { Parametric, Raster };

    QUuid       id = QUuid::createUuid();
    Kind        kind = Kind::Parametric;
    QString     opId;            // 参数步骤:操作 id;像素步骤:来源(插件名,可空)
    int         opVersion = 1;
    QVariantMap params;          // 参数步骤的完整参数(不存增量)
    bool        enabled = true;
    QString     rasterBlob;      // 像素步骤:记录目录里的像素文件名
    QString     title;           // 落盘的显示文案:操作缺席时面板仍能写出这一步是什么
    QString     detail;

    JANUS_CORE_API bool operator==(const EditStep& other) const;
};

struct EditRecord {
    int       schema = 1;
    QString   path;              // 打开时的路径(只作提示,身份看指纹)
    int       page = 0;
    qint64    size = -1;
    QDateTime modified;
    QByteArray fingerprint;      // fileFingerprint() 的结果
    QVector<EditStep> steps;
    QDateTime updated;
    // B7-T5:RAW 显影参数(RawDevelopParams::toMap)。非空时这张 RAW 的「原图」是按它显影的全尺寸图,
    // steps 都叠在它上面;只有显影、没有别的编辑时记录也要留着。
    QVariantMap source;
    bool isEmpty() const { return steps.isEmpty() && source.isEmpty(); }
};

QByteArray JANUS_CORE_API editRecordToJson(const EditRecord& record);
// 读不懂的 schema 或损坏的 JSON 返回 false;读不懂的单个步骤保留原样参数,不影响其他步骤。
bool JANUS_CORE_API editRecordFromJson(const QByteArray& json, EditRecord* out);

// 内容指纹:大小 + 头尾各 64 KiB 的 SHA-256(十六进制)。读不了返回空。
// 只读两小段,网络盘上的大图也不用整读;移动 / 改名后不变,内容被改写后基本必变。
QByteArray JANUS_CORE_API fileFingerprint(const QString& path);

// 按图存的记录库:<root>/<key>/stack.json + 像素步骤的图,另有 <root>/index.json 记
// 「路径+页 → key」。key = 指纹前 16 位 + 页号。只在调用方线程使用;写入都走原子替换。
class JANUS_CORE_API EditRecordStore {
public:
    explicit EditRecordStore(QString rootDir);

    QString rootDir() const { return m_root; }

    // 先按路径索引找,大小 / 修改时间对得上就直接用;对不上或没有索引再按指纹找
    // (文件被移动、改名时也能找回,并把索引改到新路径)。内容变了(指纹不同)返回空,
    // 由 hasStaleRecord() 判断「有旧记录但原图被改过」。
    std::optional<EditRecord> lookup(const QString& path, int page, bool* staleOut = nullptr);
    std::optional<EditRecord> find(const QString& path, int page);
    // 路径索引里有记录、但原图指纹已经变了:原图在外部被改写。
    bool hasStaleRecord(const QString& path, int page);

    // 写记录;newBlobs 是本次新出现的像素步骤图(文件名 → 图)。记录里不再引用、也不在
    // keepBlobs 里的旧图删掉(keepBlobs:本次会话里撤销掉、但重做还要用的像素步骤)。
    bool save(const EditRecord& record, const QHash<QString, QImage>& newBlobs = {},
              const QSet<QString>& keepBlobs = {});
    QImage loadBlob(const EditRecord& record, const QString& blobName) const;
    bool remove(const QString& path, int page);

    // 总量超过 maxBytes 时按最近更新时间删最旧的记录,返回删掉几条。
    int prune(qint64 maxBytes);

    static QString keyFor(const QByteArray& fingerprint, int page);

    // 记录目录:配置里指定了就用它;否则正式程序用 %LOCALAPPDATA%\JanusPic\JanusPic\edits,
    // 其他进程(测试)返回空 = 不落盘,免得按内容指纹串记录。
    static QString resolveRoot(const QString& configuredDir);
    qint64 totalBytes() const;
    bool clearAll();   // 「清除所有编辑记录」

private:
    QString recordDir(const QString& key) const;
    QString readIndex(const QString& path, int page) const;
    void writeIndex(const QString& path, int page, const QString& key);
    std::optional<EditRecord> readRecord(const QString& key) const;
    void ensureCacheSynced() const;
    void invalidateCache() const;

    QString m_root;
    mutable bool m_cacheValid = false;
    mutable QDateTime m_cachedRootMtime;
    mutable bool m_cachedIndexExists = false;
    mutable qint64 m_cachedIndexSize = -1;
    mutable QDateTime m_cachedIndexMtime;
    mutable QJsonObject m_cachedIndex;
    mutable QHash<QString, qint64> m_cachedDirSizes;
};

}  // namespace janus::core
