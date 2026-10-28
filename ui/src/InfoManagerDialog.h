#pragma once

#include "janus/core/ImageMetadata.h"
#include "janus/core/RecentFiles.h"
#include "janus/plugin/PluginManager.h"

#include <QDialog>
#include <QImage>
#include <QList>
#include <QVariantMap>

class QListWidget;
class QStackedWidget;

namespace janus::ui {

// 信息与管理统一对话框：左导航轨 + 堆叠三页（属性 / 浏览历史 / 插件管理），
// 合并原 ImagePropertiesDialog / RecentHistoryDialog / PluginManagerDialog。
// 分组逻辑见 InfoManagerModel（纯函数）；本类只做薄视图装配。
class InfoManagerDialog final : public QDialog {
    Q_OBJECT
public:
    enum class Page { Properties = 0, History = 1, Plugins = 2 };

    // filePath:当前图片的完整路径(属性页据此列位置 / 大小 / 修改);只给文件名也行。
    InfoManagerDialog(const QString& filePath,
                      const janus::core::ImageMetadata& meta,
                      const QImage& image,
                      const QList<janus::core::RecentEntry>& recent,
                      janus::plugin::IPluginManager* plugins,
                      Page initialPage = Page::Properties,
                      QWidget* parent = nullptr,
                      QSize sourcePixelSize = {},
                      const QVariantMap& knownPlugins = {});   // 插件页列「未找到」用(插件中心记下的)

signals:
    void openRequested(const QString& path);   // 历史页打开某文件
    void clearHistoryRequested();
    void removeHistoryRequested(const QString& path);   // B5-11 从历史中移除一条
    void revealRequested(const QString& path);          // B5-11 在文件夹中显示(历史行)
    void openFileRequested();                           // B5-10 无打开图像页的「打开文件…」
    void showInFolderRequested();   // P10 属性页脚:在文件夹中显示              // 历史页清空
    void manageInHubRequested();    // S17 插件页「在插件中心管理…」:对话框随即关闭,由调用方在 exec 返回后打开插件中心

private:
    QWidget* buildPropertiesPage(const QString& filePath,
                                 const janus::core::ImageMetadata& meta,
                                 const QImage& image, QSize sourcePixelSize);
    QWidget* buildHistoryPage(const QList<janus::core::RecentEntry>& recent);
    QWidget* buildPluginsPage(janus::plugin::IPluginManager* plugins, const QVariantMap& knownPlugins);

    void updateTitle(int page);

    QListWidget*    m_rail = nullptr;
    QStackedWidget* m_stack = nullptr;
    QString         m_fileName;
};

}  // namespace janus::ui
