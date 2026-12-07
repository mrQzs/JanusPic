#pragma once

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>
#include <QThreadPool>

class FavoritesStore;

// 后台一格的结果:缩略图 + 原文件是否还在(存在性也放在工作线程查,离线网络盘不卡界面)。
struct FavoriteThumb {
    QImage image;
    bool   missing = false;
};

class QFrame;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QStackedWidget;
class QTabBar;

namespace janus::core { class ICoreContext; }

// P02 收藏夹面板：按收藏时间倒序列出全部收藏，双击打开对应图片；
// 提供 m3u / JSON 导出与移除选中。非模态，store/ctx 由插件持有（非拥有指针）。
// A8:缩略图经受限线程池后台解码、渐进回填,大收藏集打开不卡 UI。
class FavoritesDialog final : public QDialog {
    Q_OBJECT
public:
    FavoritesDialog(FavoritesStore* store, janus::core::ICoreContext* ctx,
                    QWidget* parent = nullptr);
    ~FavoritesDialog() override;

    void reload();   // 重新从 store 拉取列表（toggle 后插件调用）

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void openItem(QListWidgetItem* item);
    QString activeCollection() const;   // 当前 tab 的收藏集名(空 = 全部)
    void updateCounts();                // 工具条右侧「N 项 · 已选 M」与移除钮
    void relocateMissing();             // 在用户选的文件夹里按文件名找回失效项
    void showNotice(const QString& text, const QString& folder);   // 导出成功的轻提示

    FavoritesStore*            m_store = nullptr;
    janus::core::ICoreContext* m_ctx   = nullptr;
    QListWidget*               m_list  = nullptr;
    QTabBar*                   m_tabs  = nullptr;   // P02 收藏集
    QStackedWidget*            m_body  = nullptr;   // 网格 / 空收藏集
    QLabel*                    m_empty = nullptr;
    QFrame*                    m_broken = nullptr;  // B5-09 失效条目横幅
    QLabel*                    m_brokenText = nullptr;
    QLabel*                    m_count = nullptr;
    QLabel*                    m_loading = nullptr; // 缩略图加载进度
    QFrame*                    m_notice = nullptr;  // 导出成功提示
    QLabel*                    m_noticeText = nullptr;
    QString                    m_noticeFolder;
    QPushButton*               m_removeBtn = nullptr;
    QStringList                m_missing;           // 当前列表里找不到原文件的路径
    int                        m_thumbsDone = 0;
    void updateBrokenBanner();

    // A8 后台缩略图:mapped 结果序 = item 行序;setFuture 换批即弃旧。
    QThreadPool                 m_thumbPool;
    QFutureWatcher<FavoriteThumb>* m_thumbWatcher = nullptr;
};
