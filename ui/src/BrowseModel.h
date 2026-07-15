#pragma once

#include <QDateTime>
#include <QObject>
#include <QSet>
#include <QSize>
#include <QString>
#include <QVector>

template <typename T> class QFutureWatcher;

namespace janus::core { class IImageSourceRegistry; }

namespace janus::ui {

// 文件浏览数据引擎：异步扫描目录 → 文件夹 + 受支持图片，按分组/排序/搜索给出视图，
// 暴露 Loading/Ready/Empty/Error 状态机。网格/详情/信息面板/状态栏的唯一数据源。
class BrowseModel : public QObject {
    Q_OBJECT
public:
    enum class State { Loading, Ready, Empty, Error };
    Q_ENUM(State)
    enum class Kind { Folder, Image, Raw, Gif };
    Q_ENUM(Kind)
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
    };

    explicit BrowseModel(janus::core::IImageSourceRegistry* registry,
                         QObject* parent = nullptr);
    ~BrowseModel() override;

    void setDirectory(const QString& dir);          // 启动异步扫描
    void setGroupMode(GroupMode mode);              // 重新分组（不重扫）
    void setSort(SortMode mode, bool descending);   // 重新排序（不重扫）
    void setSearch(const QString& text);            // 子串过滤名称（图片+文件夹，不重扫）

    State    state() const { return m_state; }
    QString  currentDir() const { return m_dir; }
    GroupMode groupMode() const { return m_groupMode; }
    SortMode  sortMode() const { return m_sortMode; }
    bool      sortDescending() const { return m_descending; }

    int          groupCount() const { return m_groups.size(); }
    QString      groupTitle(int group) const;
    int          itemCount(int group) const;
    const Entry& entryAt(int group, int row) const;   // 越界返回静态空 Entry

    // 目录总数：反映当前目录的全部条目，不随搜索过滤变化（用于状态栏的"N 张图片 · M 文件夹 · 大小"）。
    int    totalImages() const;
    int    totalFolders() const;
    qint64 totalBytes() const;   // 图片字节合计（目录总计，不随搜索过滤）

signals:
    void stateChanged(janus::ui::BrowseModel::State state, const QString& detail);
    void reset();   // 分组结构重建：视图须刷新

private:
    struct ScanResult {
        QString        dir;
        quint64        generation = 0;
        bool           ok = false;
        QString        error;
        QVector<Entry> folders;
        QVector<Entry> images;
    };
    struct Group { QString title; QVector<Entry> rows; };

    void onScanFinished();
    void rebuildGroups();
    void setState(State s, const QString& detail);
    // worker 入参全部按值:registry 是 CoreContext 拥有的裸指针,退出时
    // 先于全局线程池排空被销毁(app/main.cpp 先毁浏览器窗口,排队中的扫描
    // 任务随后才跑)——扩展名快照必须在 GUI 线程取好再下发,worker 侧不得
    // 持有任何宿主对象指针。
    static ScanResult scan(const QSet<QString>& imageExtUpper,
                           const QString& dir, quint64 generation);

    janus::core::IImageSourceRegistry* m_registry = nullptr;
    QString   m_dir;
    State     m_state = State::Empty;
    GroupMode m_groupMode = GroupMode::Date;
    SortMode  m_sortMode  = SortMode::Date;
    bool      m_descending = true;          // 日期默认降序
    QString   m_search;

    QVector<Entry> m_folders;   // 扫描快照（未排序）
    QVector<Entry> m_images;
    QVector<Group> m_groups;    // 计算出的视图

    QFutureWatcher<ScanResult>* m_watcher = nullptr;
    quint64 m_generation = 0;
};

}  // namespace janus::ui
