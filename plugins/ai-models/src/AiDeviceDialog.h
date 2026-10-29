#pragma once

#include "AiDialogParts.h"

#include "janus/ai/ModelStore.h"

#include <QDialog>
#include <QFutureWatcher>

#include <atomic>
#include <functional>
#include <memory>

class QButtonGroup;
class QFrame;
class QLabel;
class QPushButton;
class QTimer;
class QVBoxLayout;

namespace ai_models {

// 设计稿 B7-T3「AI 推理设备」:自动 / 每块显卡 / 只用 CPU 单选;上次显卡出错时顶部提示已回退,
// 那块显卡的行上给「重试」。显卡加速包(Windows ML 运行库)没装时先在这里同意许可并下载。
class AiDeviceDialog final : public QDialog {
    Q_OBJECT
public:
    // 选择变了以后由调用方写配置。
    using PreferenceChanged = std::function<void(const janus::ai::DevicePreference&)>;

    AiDeviceDialog(PreferenceChanged changed, ThemeColor theme, QWidget* parent = nullptr);
    ~AiDeviceDialog() override;

    void refresh();
    QString diagnostics() const;   // 「复制诊断信息」:设备型号、驱动版本、错误码,不含图片

protected:
    void reject() override;

private:
    QWidget* addRow(const QString& name, const QString& model, const QString& sub,
                    janus::plugin::ThemeToken subTone, const QString& chip, janus::plugin::ThemeToken chipTone,
                    int id, bool selectable);
    void startInstall();
    void installFinished();

    PreferenceChanged m_changed;
    ThemeColor m_theme;
    QFrame* m_alert = nullptr;
    QLabel* m_alertText = nullptr;
    QFrame* m_pack = nullptr;
    QLabel* m_packText = nullptr;
    QPushButton* m_packButton = nullptr;
    QFrame* m_list = nullptr;
    QVBoxLayout* m_rows = nullptr;
    QButtonGroup* m_group = nullptr;
    QVector<janus::ai::GpuAdapter> m_adapters;

    QFutureWatcher<janus::ai::Result> m_watcher;
    std::shared_ptr<std::atomic_bool> m_cancel;
    std::shared_ptr<janus::ai::InstallProgress> m_progress;
    QTimer* m_poll = nullptr;
    QString m_installError;
};

}  // namespace ai_models
