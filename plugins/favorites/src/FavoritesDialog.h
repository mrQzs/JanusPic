#pragma once

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>
#include <QThreadPool>

class FavoritesStore;
class QListWidget;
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

private:
    FavoritesStore*            m_store = nullptr;
    janus::core::ICoreContext* m_ctx   = nullptr;
    QListWidget*               m_list  = nullptr;
    QTabBar*                   m_tabs  = nullptr;   // P02 收藏集

    // A8 后台缩略图:mapped 结果序 = item 行序;setFuture 换批即弃旧。
    QThreadPool                 m_thumbPool;
    QFutureWatcher<QImage>*     m_thumbWatcher = nullptr;
};
