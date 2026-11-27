#pragma once

#include "ArchiveTreeNode.h"

#include "janus/core/ArchiveBrowseSession.h"
#include "janus/core/LibraryIndexStore.h"
#include "janus/core/VideoThumbnailer.h"   // F27:VideoMeta(旁表值类型)

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QSize>
#include <QString>
#include <QVector>

#include <memory>
#include <optional>

template <typename T> class QFutureWatcher;

namespace janus::core { class IImageSourceRegistry; }

namespace janus::ui {

// 文件浏览数据引擎：异步扫描目录 → 文件夹 + 受支持图片，按分组/排序/搜索给出视图，
// 暴露 Loading/Ready/Empty/Error 状态机。网格/详情/信息面板/状态栏的唯一数据源。
// F21 浏览器片3:双源状态机(SourceMode{Disk,Archive}+sourceEpoch,设计 §4.2)
// ——归档模式数据来自 core::ArchiveBrowseSession(独立会话),虚拟目录树由
// displayPath 重建,分组/排序/搜索管线复用;磁盘语义零改动。
class BrowseModel : public QObject {
    Q_OBJECT
public:
    enum class State { Loading, Ready, Empty, Error };
    Q_ENUM(State)
    // F21 片3:Archive=磁盘网格中的压缩包(可进入);ArchiveDir=归档内虚拟子
    // 目录。两者 isFolder=true(可进入不可解码),激活行为按 kind 分流(片4)。
    // F27 片2:Video=按扩展名认领的视频文件(缩略图/元数据走 Shell 管线,
    // 激活外呼系统播放器)。
    enum class Kind { Folder, Image, Raw, Gif, Archive, ArchiveDir, Video };
    Q_ENUM(Kind)
    // F27 片2:视图级内容过滤(文件夹/压缩包=导航结构恒显,设计 T6);
    // requested=用户选择(持久),归档模式下 effective 恒 All(归档全图,
    // Videos 不空视图),快照恢复与 sort/group/search 同机制。
    enum class KindFilter { All, Images, Videos };
    Q_ENUM(KindFilter)
    enum class GroupMode { Date, Name };
    Q_ENUM(GroupMode)
    enum class SortMode { Name, Date, Size, Type };
    Q_ENUM(SortMode)

    struct Entry {
        QString   path;
        QString   name;
        bool      isFolder = false;
        Kind      kind = Kind::Image;
        QString   ext;            // 大写无点，如 "JPG"/"ARW"；文件夹为空
        QSize     pixelSize;      // 图片像素尺寸；文件夹/读取失败为无效 QSize
        qint64    bytes = 0;
        QDateTime mtime;
        int       childCount = 0; // 文件夹的直接条目数
        int       naturalId = -1; // F21 片3:归档图片的逻辑自然序 id(磁盘恒 -1)
    };

    explicit BrowseModel(janus::core::IImageSourceRegistry* registry,
                         QObject* parent = nullptr);
    ~BrowseModel() override;

    void setDirectory(const QString& dir);          // 启动异步扫描(归档模式下=隐式退出归档)
    void setGroupMode(GroupMode mode);              // 重新分组（不重扫）
    void setSort(SortMode mode, bool descending);   // 重新排序（不重扫）
    void setSearch(const QString& text);            // 子串过滤名称（图片+文件夹，不重扫）
    void setKindFilter(KindFilter filter);          // F27:视图级过滤(不重扫)
    KindFilter kindFilter() const { return m_requestedFilter; }   // requested

    State    state() const { return m_state; }
    QString  currentDir() const { return m_dir; }
    GroupMode groupMode() const { return m_groupMode; }
    SortMode  sortMode() const { return m_sortMode; }
    bool      sortDescending() const { return m_descending; }
    QString   search() const { return m_search; }   // 片3(二审中2):窗口层读回同步

    int          groupCount() const { return m_groups.size(); }
    QString      groupTitle(int group) const;
    int          itemCount(int group) const;
    const Entry& entryAt(int group, int row) const;   // 越界返回静态空 Entry

    // 目录总数：反映当前(虚拟)目录的全部条目，不随搜索/过滤变化。
    // F27 计数口径(二审 M5):totalImages 仅 Image/Raw/Gif(不含视频),
    // totalBytes 仅图片字节(口径不变),totalVideos 仅 Video。
    int    totalImages() const;
    int    totalVideos() const;     // F27 片2
    int    totalFolders() const;    // 片3:按 kind 计数(Folder/ArchiveDir),压缩包不算
    int    totalArchives() const;   // 片3:磁盘目录中的压缩包条目数
    qint64 totalBytes() const;      // 图片字节合计（目录总计，不随搜索过滤）

    // ---- F27 片2 · 视频元数据旁表(设计 T4:单一真源,Entry 不扩) ----
    // 回投校验 path 属当前源(kind==Video 条目在册),异源丢弃;写表后发
    // entryMetaUpdated。旁表只随源切换清空(sourceChanged),排序/搜索的
    // reset 不清(二审高1)。
    void applyVideoMeta(const QString& path, const janus::core::VideoMeta& meta);
    janus::core::VideoMeta videoMetaFor(const QString& path) const;
    // F27 片4:按路径查条目 Kind(详情视图缩略路由分流用;不在册返回
    // Kind::Image——调用方仅据 Video 分流,未知路径按图走原管线)。
    Kind entryKindForPath(const QString& path) const;

    // ---- F21 片3 · 归档模式(设计 §4.2) ----
    void enterArchive(const QString& archivePath);  // Loading→(finished)Ready/Error
    void leaveArchive();                             // 释放会话,回 m_dir 重扫磁盘
    void setArchiveInnerDir(const QString& rel);     // 虚拟子目录("" = 根;仅 Ready/Empty 生效)
    bool     isArchiveMode() const { return m_mode == SourceMode::Archive; }
    // ---- B5-T2 · 图库组合筛选结果视图 ----
    void setFilteredEntries(const QString& label,
                            const QVector<janus::core::IndexedFileRecord>& records);
    void clearFilteredEntries();
    bool isFilteredMode() const { return m_filteredMode; }
    QString filterLabel() const { return m_filterLabel; }
    QString  archivePath() const;
    QString  archiveInnerDir() const { return m_archiveInner; }
    QString  archiveDisplayName() const;
    int      archiveTotalImages() const { return m_archiveEntries.size(); }
    quint64  archiveTotalBytes() const;              // Σ解压大小
    quint64  archiveFileBytes() const;               // 压缩包自身大小(压缩率分子)
    const ArchiveTreeNode& archiveTree() const { return m_archiveTree; }

    // 纯函数(TDD 主战场):从 displayPath('/' 分隔,导出边界已归一)重建
    // 虚拟目录层级;子目录名序(QCollator numeric),imageCount=直属图片数。
    static ArchiveTreeNode buildArchiveTree(
        const QVector<janus::core::ArchiveBrowseEntry>& entries);

signals:
    void stateChanged(janus::ui::BrowseModel::State state, const QString& detail);
    void reset();   // 分组结构重建：视图须刷新
    void archiveLoadProgress(int imagesSoFar);   // 读取索引条计数(「已抽取 n 张」)
    // F27 片2:源切换边界(sourceEpoch 递增处:setDirectory/enterArchive/
    // leaveArchive)——旁表/网格占位集/队列代际的唯一清空信号(二审高1:
    // 排序/搜索的 reset 不是此边界)。
    void sourceChanged();
    // F27 片2:某视频条目元数据已回补(视图局部重绘/面板刷新)。
    void entryMetaUpdated(const QString& path);

private:
    enum class SourceMode { Disk, Archive };

    struct ScanResult {
        QString        dir;
        quint64        generation = 0;
        bool           ok = false;
        QString        error;
        QVector<Entry> folders;
        QVector<Entry> images;
    };
    struct Group { QString title; QVector<Entry> rows; };
    // 片3(二审中2):Disk→Archive 才快照;Archive→Archive 保留;
    // Archive→Disk(leaveArchive 与 setDirectory 隐式退出)统一恢复。
    struct ViewSnapshot {
        SortMode   sort;
        bool       descending;
        GroupMode  group;
        QString    search;
        KindFilter kindFilter;   // F27(二审 M5):随快照存取
    };

    void onScanFinished();
    void onArchiveFinished();
    void applyArchiveView();                    // 由条目+innerDir 重建视图集合
    void exitArchiveToDisk();                   // 释放会话+恢复快照(不重扫)
    void rebuildGroups();
    void setState(State s, const QString& detail);
    static QString archiveErrorText(janus::core::ArchiveBrowseStatus st);
    // worker 入参全部按值:registry 是 CoreContext 拥有的裸指针,退出时
    // 先于全局线程池排空被销毁(app/main.cpp 先毁浏览器窗口,排队中的扫描
    // 任务随后才跑)——扩展名快照必须在 GUI 线程取好再下发,worker 侧不得
    // 持有任何宿主对象指针。
    static ScanResult scan(const QSet<QString>& imageExtUpper,
                           const QSet<QString>& archiveExtUpper,
                           const QSet<QString>& videoExtUpper,
                           const QString& dir, quint64 generation);
    KindFilter effectiveKindFilter() const;   // 归档恒 All(二审 M5)
    void bumpSourceEpoch();   // epoch++ + 清旁表 + emit sourceChanged(单点)

    janus::core::IImageSourceRegistry* m_registry = nullptr;
    QString   m_dir;
    State     m_state = State::Empty;
    GroupMode m_groupMode = GroupMode::Date;
    SortMode  m_sortMode  = SortMode::Date;
    bool      m_descending = true;          // 日期默认降序
    QString   m_search;

    QVector<Entry> m_folders;   // 扫描快照（未排序）
    QVector<Entry> m_images;    // 文件条目(命名沿用;F27 起含 Kind::Video)
    KindFilter m_requestedFilter = KindFilter::All;   // F27
    QHash<QString, janus::core::VideoMeta> m_videoMeta;   // F27 旁表(单一真源)
    QVector<Group> m_groups;    // 计算出的视图

    QFutureWatcher<ScanResult>* m_watcher = nullptr;
    quint64 m_generation = 0;

    // ---- F21 片3 · 双源状态机 ----
    SourceMode m_mode = SourceMode::Disk;
    quint64    m_sourceEpoch = 0;           // 任一源切换入口 ++(统一不变量)
    std::unique_ptr<janus::core::ArchiveBrowseSession> m_session;
    QString    m_archiveInner;              // 当前虚拟目录(""=根)
    QVector<janus::core::ArchiveBrowseEntry> m_archiveEntries;   // 全包自然序
    ArchiveTreeNode m_archiveTree;
    std::optional<ViewSnapshot> m_diskSnapshot;
    bool    m_filteredMode = false;
    QString m_filterLabel;
};

}  // namespace janus::ui
