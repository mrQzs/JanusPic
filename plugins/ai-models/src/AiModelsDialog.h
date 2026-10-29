#pragma once

#include "janus/ai/ModelStore.h"
#include "janus/plugin/ThemeTypes.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QHash>

#include <atomic>
#include <functional>
#include <memory>

class QFrame;
class QHBoxLayout;
class QLabel;
class QTimer;

namespace ai_models {

class AiUsageBar;

// 设计稿 B7-T1「AI 模型」:本机占用条 + 共享运行库与各模型的状态行(下载 / 重试 / 删除),
// 底部是模型位置与「更改位置…」。下载一次只跑一个,和插件里的安装共用同一把安装锁。
class AiModelsDialog final : public QDialog {
    Q_OBJECT
public:
    // 位置改了以后由调用方写配置(空 = 回到默认位置)。
    using RootChanged = std::function<void(const QString& root)>;
    // 主题色(插件从 IThemeService 取;空 = 按调色板近似)。
    using ThemeColor = std::function<QColor(janus::plugin::ThemeToken)>;

    AiModelsDialog(RootChanged rootChanged, ThemeColor themeColor, QWidget* parent = nullptr);
    ~AiModelsDialog() override;

    void refresh();
    bool installing() const { return m_runningRow >= 0; }

protected:
    void reject() override;

private:
    struct Row {
        QWidget* widget = nullptr;
        QLabel* name = nullptr;
        QLabel* model = nullptr;
        QLabel* sub = nullptr;
        QLabel* size = nullptr;
        QLabel* chip = nullptr;
        QHBoxLayout* buttons = nullptr;
    };

    Row addRow(int index);
    void fillRow(int index);
    void setChip(const Row& row, const QString& text, janus::plugin::ThemeToken tone);
    QPushButton* rowButton(const Row& row, const QString& text, const QString& kind, const QString& objectName);
    void refreshUsage();
    void startInstall(int index);
    void installFinished();
    void confirmRemove(int index);
    void changeLocation();
    QColor color(janus::plugin::ThemeToken token) const;
    int px(qreal design) const;   // 设计稿字号按当前字体等比缩放

    RootChanged m_rootChanged;
    ThemeColor m_themeColor;
    AiUsageBar* m_bar = nullptr;
    QLabel* m_legend[3] = {};
    QLabel* m_usageText = nullptr;
    QVector<Row> m_rows;   // 0 = 共享运行库,之后按 allModels() 顺序
    QLabel* m_location = nullptr;
    QPushButton* m_clean = nullptr;
    QPushButton* m_move = nullptr;

    QFutureWatcher<janus::ai::Result> m_watcher;
    std::shared_ptr<std::atomic_bool> m_cancel;
    std::shared_ptr<janus::ai::InstallProgress> m_progress;
    int m_runningRow = -1;
    QHash<int, janus::ai::Result> m_failures;   // 行号 → 上一次下载失败
    QTimer* m_poll = nullptr;
};

}  // namespace ai_models
