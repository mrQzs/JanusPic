#include <QCoreApplication>
#include "ConvertDialog.h"
#include "ConvertEngine.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/PluginDialogHost.h"
#include <QDateTime>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QImage>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>

namespace {

constexpr auto kConvertCommandId = "com.janus.convert.dialog";

// P22 格式转换 / RAW 冲洗：非破坏导出（原文件不动），对话框内直接写盘，
// 不走 applyImage 替换显示图。RAW 源在打开对话框时全尺寸解码作为冲洗基底。
class ConvertPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.convert");
        m.name      = QStringLiteral("Convert");
        m.version   = QStringLiteral("1.0.0");
        m.author    = QStringLiteral("JanusPic");
        m.license   = QStringLiteral("Apache-2.0");
        m.abi       = QStringLiteral("janus-plugin-2.3");
        m.category  = QStringLiteral("edit");
        m.lazy      = false;
        m.load_mode = QStringLiteral("in-process");
        m.ui_anchors = {QStringLiteral("main_menu/plugins")};
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        m_ctx = ctx;
        if (!m_ctx || !m_ctx->commands() || !m_ctx->services()) return false;
        m_edit = m_ctx->services()->get<janus::uikit::IImageEditUiService>();
        if (!m_edit) return false;
        // H5b 复核修正:解码请求串行(latest-wins 下并行只费内存)。
        m_rawPool.setMaxThreadCount(1);

        janus::plugin::Command cmd;
        cmd.id       = QString::fromLatin1(kConvertCommandId);
        cmd.title    = qtTrId("格式转换 / RAW 冲洗(&V)...");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Alt+V");
        cmd.trigger  = [this]() { onConvert(); };
        if (!m_ctx->commands()->registerCommand(cmd)) return false;
        // guard 统一持有 watcher(含 pending deleteLater),shutdown 同步
        // 销毁。确认轮低1:注册失败时 shutdown 不会被调,guard 必须在注册
        // 成功后才分配,防初始化失败路径泄漏。
        m_rawGuard = new QObject;
        return true;
    }

    void deactivate() override { m_dialogHost.destroy(); }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kConvertCommandId));
        // H5b 片2:先归零在飞 RAW 解码 worker——闭包代码在本 DLL,unloadAll
        // 解映射前必须 join(loadRawFullSize 不可中断,等待有界:单文件解码)。
        // 复核修正:世代作废 + guard 同步销毁(watcher 连同 pending
        // deleteLater/未决回调一起收,不留越过插件销毁的连接 functor)。
        ++m_rawGen;
        delete m_rawGuard;
        m_rawGuard = nullptr;
        m_rawPool.clear();
        m_rawPool.waitForDone();
        // 确认轮中1:光标只在 0→1 压过一次,恢复也只弹一次——按 in-flight
        // 次数循环弹会把宿主其他 override 光标一并弹掉。
        if (m_rawInFlight > 0) {
            QGuiApplication::restoreOverrideCursor();
            m_rawInFlight = 0;
        }
        m_dialogHost.destroy();
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
    static janus::uikit::PluginDialogHostOptions dialogOptions() {
        return {true, true, false, Qt::WindowModal};
    }

    void onConvert() {
        if (!m_edit || !m_ctx || !m_ctx->document()) return;
        auto* doc = m_ctx->document();
        if (!doc->isOpen()) return;
        const QString path = doc->currentPath();

        if (m_dialogHost.raiseIfOpen(dialogOptions())) {
            return;
        }

        // 冲洗基底:RAW 全尺寸解码(导出精度)。H5b 片2(审查遗留):解码
        // 离 GUI 线程——45MP RAW 同步 unpack+demosaic 曾冻 UI 数秒。复核
        // 修正:latest-wins 世代闸——每次触发都提交(串行池),回调只认
        // 最新世代;A解码中切B再触发,B 不再被单飞挡掉、A 的过期结果丢弃。
        if (convert_engine::isRawFile(path)) {
            const quint64 gen = ++m_rawGen;
            const QFileInfo fi(path);
            const QDateTime mtime = fi.lastModified();   // 文件快照:同路径
            const qint64 fsize = fi.size();              // 被替换也判过期
            if (m_rawInFlight++ == 0)
                QGuiApplication::setOverrideCursor(Qt::BusyCursor);
            auto* watcher = new QFutureWatcher<QImage>(m_rawGuard);
            QObject::connect(
                watcher, &QFutureWatcherBase::finished, watcher,
                [this, watcher, path, gen, mtime, fsize]() {
                    // 复核修正 H1':takeResult 移出结果存储——RGBA64 全尺寸
                    // (45MP≈360MB)不得钉在成员 future 里等下一次请求。
                    QImage img = watcher->future().takeResult();
                    watcher->deleteLater();   // guard 子对象,shutdown 兜底
                    if (--m_rawInFlight == 0)
                        QGuiApplication::restoreOverrideCursor();
                    if (gen != m_rawGen) return;   // 已被更新请求取代
                    if (!m_edit || !m_ctx || !m_ctx->document()
                        || !m_ctx->document()->isOpen()
                        || m_ctx->document()->currentPath() != path)
                        return;
                    const QFileInfo now(path);
                    if (now.lastModified() != mtime || now.size() != fsize)
                        return;   // 解码期间文件被替换:按过期丢弃
                    // 解码期间可能已开了非 RAW 对话框:不覆盖跟踪指针。
                    if (m_dialogHost.raiseIfOpen(dialogOptions())) {
                        return;
                    }
                    // H5a 像素闸拒绝/解码失败 → 回退当前显示图(原语义)。
                    if (img.isNull()) img = m_edit->currentImage();
                    if (img.isNull()) return;
                    openDialogWith(img, path);
                });
            watcher->setFuture(QtConcurrent::run(&m_rawPool, [path]() {
                return convert_engine::loadRawFullSize(path);
            }));
            return;
        }
        const QImage source = m_edit->currentImage();
        if (source.isNull()) return;
        openDialogWith(source, path);
    }

    void openDialogWith(const QImage& source, const QString& path) {
        const QStringList entries = m_ctx->navigator()
            ? m_ctx->navigator()->entries() : QStringList{};
        m_dialogHost.open(m_ctx, dialogOptions(), [&](QWidget* parent) {
            return new ConvertDialog(source, path, entries, parent);
        });
    }

    janus::core::ICoreContext*      m_ctx  = nullptr;
    janus::uikit::IImageEditUiService* m_edit = nullptr;
    janus::uikit::PluginDialogHost<ConvertDialog> m_dialogHost;
    // H5b 片2:开框 RAW 解码 worker 态(自有串行池,shutdown join 卸载
    // 安全;guard 统一持有 watcher;世代计数 latest-wins)。
    QThreadPool m_rawPool;
    QObject*    m_rawGuard    = nullptr;
    quint64     m_rawGen      = 0;
    int         m_rawInFlight = 0;
};

}  // namespace

JANUS_PLUGIN_EXPORT(ConvertPlugin)
