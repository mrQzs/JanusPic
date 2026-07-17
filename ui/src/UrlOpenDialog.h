#pragma once

#include <QDialog>

class QLabel;
class QLineEdit;
class QPushButton;

namespace janus::ui {

// F11(P42)打开网络图片对话框(设计 打开网络图片.dc:#dialog)。
// 片1=输入态:URL 输入行(link 前缀/内建清空)+ 粘贴钮 + 即时校验驱动
// 主钮 + 格式提示行。仓内对话框范式:系统标题栏(非自绘头/遮罩,记录
// 在案偏差)、全局 QSS 属性段、fontMetrics 自适应、自身零副作用(下载
// 由调用方在 accepted 后经 openImageFromUrl 发起;片2 起加载态迁入)。
// 校验口径与 UrlImageFetcher::looksLikeSupportedUrl 一致(file:// 放行
// =测试缝同径)。
class UrlOpenDialog final : public QDialog {
    Q_OBJECT
public:
    explicit UrlOpenDialog(QWidget* parent = nullptr);

    void setUrl(const QString& url);     // 预填(剪贴板/最近网址)并校验
    QString url() const;                 // trim 后的输入

private:
    void revalidate();

    QLineEdit*   m_input = nullptr;
    QPushButton* m_primary = nullptr;
};

}  // namespace janus::ui
