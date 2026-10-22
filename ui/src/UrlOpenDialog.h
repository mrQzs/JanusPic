#pragma once

#include <QDialog>
#include <QElapsedTimer>

class QCheckBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;

namespace janus::base { class IConfigStore; }

namespace janus::ui {

// F11(P42)打开网络图片对话框(设计 打开网络图片.dc:#dialog)。
// 片1=输入态:URL 输入行(link 前缀/内建清空)+ 粘贴钮 + 即时校验驱动
// 主钮 + 格式提示行。片2=加载态:确定/不确定进度条 + 百分比/字节/速度
// 读数 + 「取消」回输入态;主钮改发 downloadRequested(对话框自身仍零
// 下载副作用,fetcher 由宿主经 openImageFromUrl 驱动并把信号回喂)。
// 仓内对话框范式:系统标题栏(非自绘头/遮罩,记录在案偏差)、全局 QSS
// 属性段、fontMetrics 自适应。校验口径与 looksLikeSupportedUrl 一致
// (file:// 放行=测试缝同径)。
class UrlOpenDialog final : public QDialog {
    Q_OBJECT
public:
    // cfg 供最近网址持久化(键 ui/openUrl/recentUrls,近→远,上限 5;
    // 稿未定条数/清除口,自定并带「清除」钮);nullptr=无最近列表(单测便利)。
    explicit UrlOpenDialog(base::IConfigStore* cfg = nullptr,
                           QWidget* parent = nullptr);

    void setUrl(const QString& url);     // 预填(剪贴板/最近网址)并校验
    QString url() const;                 // trim 后的输入
    bool isLoading() const noexcept { return m_loading; }
    void enterLoading();                 // 宿主受理下载后进加载态
    QString successFileName() const { return m_successName; }   // 状态栏 toast
    void setKeepCopyDir(const QString& dir);   // 测试缝:副本落地目录注入

public slots:
    void setProgress(qint64 receivedBytes, qint64 totalBytes);
    void showSuccess(const QString& localPath);   // fetched → 成功卡停留
    void finishSuccess();                // 直接关框(showSuccess 的旁路)
    void returnToInput();                // 取消 → 回输入态
    // failedWithKind → 三错误分型卡(Cancelled 静默回输入态)。
    void showFailure(int kind, const QString& error, const QString& extHint);

signals:
    // 主钮(输入态,URL 已过校验):宿主经 openImageFromUrl 发起下载。
    void downloadRequested(const QString& url);
    // 加载中取消(卡内「取消」回输入态;Esc/底部取消关框同时发出)。
    void cancelRequested();
    // 片4:「保留副本」落盘完成(destPath 为实际写入路径,宿主提示)。
    void copyKept(const QString& destPath);
    // 复核修正(高):副本失败不静默(目录不可写/满盘/复制失败)。
    void copyFailed(const QString& destPath);

protected:
    void reject() override;              // 加载中关框=取消下载

private:
    // 阶段机(设计 §12):Input → Loading → Success | ErrNet | ErrType |
    // ErrUnsup;错误/成功态下输入变化自动回 Input。
    enum class Stage { Input, Loading, Success, ErrNet, ErrType, ErrUnsup };

    void revalidate();
    void setStage(Stage s);
    void applyPrimaryFace();             // 主钮文案/图标随阶段
    void rebuildRecentList();            // 片4:最近网址行重建(仅输入态显)
    void pushRecentUrl(const QString& url);   // 去重置顶+截断+落库

    QLineEdit*    m_input = nullptr;
    QPushButton*  m_primary = nullptr;
    QWidget*      m_loadingBox = nullptr;
    QProgressBar* m_bar = nullptr;
    QLabel*       m_loadText = nullptr;
    QLabel*       m_percent = nullptr;   // B3-14 加载行右侧百分比
    QPushButton*  m_cancel = nullptr;    // 底部:输入态「取消」/ 加载中「取消下载」/ 成功「关闭」
    QLabel*       m_bytes = nullptr;
    QLabel*       m_speed = nullptr;
    QWidget*      m_successBox = nullptr;
    QLabel*       m_thumb = nullptr;
    QLabel*       m_okName = nullptr;
    QLabel*       m_okMeta = nullptr;
    QWidget*      m_errorBox = nullptr;
    QLabel*       m_errIcon = nullptr;
    QLabel*       m_errTitle = nullptr;
    QLabel*       m_errBody = nullptr;
    QPushButton*  m_retry = nullptr;
    QWidget*      m_recentBox = nullptr; // 片4:最近网址(仅输入态)
    QCheckBox*    m_keep = nullptr;      // 片4:保留副本
    base::IConfigStore* m_cfg = nullptr;
    QString       m_keepDir;             // 副本目录(默认图片目录,可注入)
    QString       m_pendingUrl;          // 本次下载 URL(成功后记最近)
    QString       m_successName;         // 成功文件名(状态栏 toast)
    QElapsedTimer m_startedAt;           // 速度读数
    Stage         m_stage = Stage::Input;
    bool          m_loading = false;     // == (m_stage==Loading),兼容读法
};

}  // namespace janus::ui
