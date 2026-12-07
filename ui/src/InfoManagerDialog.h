#pragma once

#include "janus/core/ImageMetadata.h"
#include "janus/core/RecentFiles.h"
#include "janus/plugin/PluginManager.h"

#include "ImageHistogram.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>
#include <QList>
#include <QVariantMap>

#include <memory>

class QCheckBox;
class QLabel;
class QListWidget;
class QStackedWidget;
class QTreeWidget;
class QTreeWidgetItem;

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
    ~InfoManagerDialog() override;

    // B5-10:直方图按预览采样时,给出按原图逐块统计的任务,属性页才出现「按原图精确计算」。
    // 任务在工作线程上跑,须自持所需的数据(金字塔 / 像素后备的共享所有权)。
    using ExactHistogramJob = std::function<std::optional<RgbHistogram>(
        const std::atomic_bool* cancel, const std::function<void(int)>& progress)>;
    void setExactHistogramJob(ExactHistogramJob job);

signals:
    void openRequested(const QString& path);   // 历史页打开某文件
    void clearHistoryRequested();
    void removeHistoryRequested(const QString& path);   // B5-11 从历史中移除一条
    void revealRequested(const QString& path);          // B5-11 在文件夹中显示(历史行)
    void openFileRequested();                           // B5-10 无打开图像页的「打开文件…」
    void showInFolderRequested();   // P10 属性页脚:在文件夹中显示              // 历史页清空
    void metadataPrivacyRequested(); // F30 属性页脚:隐私擦除与 EXIF 编辑
    void manageInHubRequested();    // S17 插件页「在插件中心管理…」:对话框随即关闭,由调用方在 exec 返回后打开插件中心

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QWidget* buildPropertiesPage(const QString& filePath,
                                 const janus::core::ImageMetadata& meta,
                                 const QImage& image, QSize sourcePixelSize);
    QWidget* buildHistoryPage(const QList<janus::core::RecentEntry>& recent);
    QWidget* buildPluginsPage(janus::plugin::IPluginManager* plugins, const QVariantMap& knownPlugins);

    void updateTitle(int page);
    void setExactHistogram(bool on);
    void stopExactHistogram();
    void openHistoryItem(QTreeWidgetItem* item);

    QListWidget*    m_rail = nullptr;
    QStackedWidget* m_stack = nullptr;
    QTreeWidget*    m_histTree = nullptr;
    QString         m_fileName;
    HistogramView*  m_histo = nullptr;
    QLabel*         m_sampledPill = nullptr;
    QWidget*        m_exactRow = nullptr;
    QCheckBox*      m_exactSwitch = nullptr;
    RgbHistogram    m_previewHist;
    std::optional<RgbHistogram> m_exactHist;   // 算过一次就留着,来回切不重算
    ExactHistogramJob m_exactJob;
    std::shared_ptr<std::atomic_bool> m_exactCancel;
    QFutureWatcher<std::optional<RgbHistogram>> m_exactWatcher;
};

}  // namespace janus::ui
