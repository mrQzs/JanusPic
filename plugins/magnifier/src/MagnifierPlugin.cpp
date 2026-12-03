#include <QCoreApplication>
#include "MagnifierEngine.h"
#include "MagnifierWidget.h"
#include "janus/base/ConfigStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/ICanvasViewportService.h"
#include "janus/uikit/IHostUiService.h"
#include "janus/uikit/IImageEditUiService.h"
#include <QEvent>
#include <QMouseEvent>
#include <QPointer>

namespace {

// 放大镜控制器：装在视口上的事件过滤器，按住左键弹出放大镜浮窗跟随鼠标。
class MagnifierController : public QObject {
public:
    MagnifierController(janus::uikit::IImageEditUiService* edit,
                        janus::plugin::IServiceLocator* services,
                        janus::base::IConfigStore* cfg)
        : m_edit(edit), m_services(services), m_cfg(cfg) {}

    ~MagnifierController() override {
        // widget 挂在主窗以便发现，须随控制器一并销毁，否则 reload 累积同名残留。
        delete m_widget;
    }

    bool enabled() const { return m_enabled; }

    void setEnabled(bool on) {
        if (on == m_enabled) return;
        m_enabled = on;
        if (on) {
            if (!m_viewport || !m_widget) locateView();
            if (m_viewport) m_viewport->installEventFilter(this);
        } else {
            if (m_viewport) m_viewport->removeEventFilter(this);
            hide();
        }
    }

protected:
    bool eventFilter(QObject* watched, QEvent* e) override {
        if (!m_enabled || !m_viewport || watched != m_viewport)
            return QObject::eventFilter(watched, e);
        switch (e->type()) {
        case QEvent::MouseButtonPress:
            if (static_cast<QMouseEvent*>(e)->button() == Qt::LeftButton) {
                m_active = true;
                // 每次拖动会话只取一次显示图（已 ARGB32），避免每次 move 全图拷贝+转换
                // （Codex review P2）。后续 move 复用，per-move 降为 O(补丁大小)。
                m_cached = displayedImage();
                if (!m_cached.isNull() && m_cached.format() != QImage::Format_ARGB32)
                    m_cached = m_cached.convertToFormat(QImage::Format_ARGB32);
                updateAt(static_cast<QMouseEvent*>(e)->position().toPoint());
                return true;   // 抢占左键，避免触发平移
            }
            break;
        case QEvent::MouseMove:
            if (m_active) {
                updateAt(static_cast<QMouseEvent*>(e)->position().toPoint());
                return true;
            }
            break;
        case QEvent::MouseButtonRelease:
            if (m_active && static_cast<QMouseEvent*>(e)->button() == Qt::LeftButton) {
                m_active = false;
                m_cached = QImage();   // 释放本次会话缓存
                hide();
                return true;
            }
            break;
        default:
            break;
        }
        return QObject::eventFilter(watched, e);
    }

private:
    void locateView() {
        if (!m_services) return;
        if (!m_viewport) {
            if (auto* canvas = m_services->get<janus::uikit::ICanvasViewportService>())
                m_viewport = canvas->viewportWidget();
        }
        if (!m_widget) {
            if (auto* host = m_services->get<janus::uikit::IHostUiService>()) {
                if (QWidget* mw = host->hostWindow())
                    m_widget = new MagnifierWidget(mw);   // 挂主窗便于发现/随之销毁
            }
        }
    }

    double zoom() const {
        const double z = m_cfg ? m_cfg->get(QStringLiteral("plugins/magnifier/zoom"), 3.0).toDouble() : 3.0;
        return qBound(1.5, z, 8.0);
    }
    magnifier::Shape shape() const {
        const QString s = m_cfg ? m_cfg->get(QStringLiteral("plugins/magnifier/shape"),
                                              QStringLiteral("circle")).toString()
                                : QStringLiteral("circle");
        return s == QLatin1String("square") ? magnifier::Shape::Square : magnifier::Shape::Circle;
    }

    // 取场景中实际显示的图（已应用旋转/翻转），与 mapViewportToImage 坐标空间一致。
    // 缺显示图时回退到源图。
    QImage displayedImage() const {
        if (m_services) {
            if (auto* canvas = m_services->get<janus::uikit::ICanvasViewportService>()) {
                const QImage img = canvas->displayedImage();
                if (!img.isNull()) return img;
            }
        }
        return m_edit ? m_edit->currentImage() : QImage();
    }

    void updateAt(const QPoint& viewportPos) {
        auto* canvas = m_services ? m_services->get<janus::uikit::ICanvasViewportService>() : nullptr;
        if (!m_viewport || !m_widget || !m_edit || !canvas) return;
        const QImage& img = m_cached;   // 本次拖动会话的缓存显示图（ARGB32）
        if (img.isNull()) { hide(); return; }
        const QPoint center = canvas->mapViewportToImage(viewportPos).toPoint();   // 场景=显示图像素坐标
        m_widget->setParams(img, center, zoom(), shape());
        // 浮窗摆在光标右下，略让开避免遮挡。
        const QPoint global = m_viewport->mapToGlobal(viewportPos);
        m_widget->move(global + QPoint(24, 24));
        m_widget->show();
        m_widget->raise();
    }

    void hide() { if (m_widget) m_widget->hide(); }

    janus::uikit::IImageEditUiService* m_edit     = nullptr;
    janus::plugin::IServiceLocator* m_services = nullptr;
    janus::base::IConfigStore*      m_cfg      = nullptr;
    QPointer<QWidget>               m_viewport;
    QPointer<MagnifierWidget>       m_widget;
    QImage m_cached;          // 当前拖动会话的显示图缓存（ARGB32）
    bool m_enabled = false;
    bool m_active  = false;
};

class MagnifierPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.magnifier");
        m.name      = QStringLiteral("Magnifier");
        m.version   = QStringLiteral("1.0.0");
        m.author    = QStringLiteral("JanusPic");
        m.license   = QStringLiteral("Apache-2.0");
        m.abi       = QStringLiteral("janus-plugin-2.3");
        m.category  = QStringLiteral("experience");
        m.lazy      = false;
        m.load_mode = QStringLiteral("in-process");
        m.ui_anchors = {QStringLiteral("main_menu/plugins")};
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        m_ctx = ctx;
        if (!m_ctx || !m_ctx->commands() || !m_ctx->services()) return false;
        auto* edit = m_ctx->services()->get<janus::uikit::IImageEditUiService>();
        if (!edit) return false;
        m_ctrl = new MagnifierController(edit, m_ctx->services(), m_ctx->config());

        janus::plugin::Command cmd;
        cmd.id       = QStringLiteral("com.janus.magnifier.toggle");
        cmd.title    = qtTrId("放大镜（按住左键，M 开关）");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("M");
        cmd.trigger  = [this]() { if (m_ctrl) m_ctrl->setEnabled(!m_ctrl->enabled()); };
        return m_ctx->commands()->registerCommand(cmd);
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QStringLiteral("com.janus.magnifier.toggle"));
        if (m_ctrl) {
            m_ctrl->setEnabled(false);   // 先摘事件过滤器、隐藏浮窗
            delete m_ctrl;               // 同步销毁：析构连带删除挂在主窗的 widget
        }
        m_ctrl = nullptr;
        m_ctx = nullptr;
    }

private:
    janus::core::ICoreContext* m_ctx  = nullptr;
    QPointer<MagnifierController> m_ctrl;
};

}  // namespace

JANUS_PLUGIN_EXPORT(MagnifierPlugin)
