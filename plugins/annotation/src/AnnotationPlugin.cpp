#include "AnnotationDoc.h"
#include "AnnotationDialog.h"

#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IImageEditUiService.h"

#include <QApplication>
#include <QDialog>
#include <QImage>
#include <QInputDialog>
#include <QRect>
#include <QStringList>
#include <QUndoCommand>
#include <QUndoStack>

#include <utility>

namespace {

// 非破坏式标注会话：维护矢量文档 + 原始底图，每次操作后重扁平化到显示。
// 撤销/重做对整文档快照，保持矢量对象的 z-order 与可编辑性。
class AnnotationSession {
public:
    void setEdit(janus::ui::IImageEditUiService* edit) { m_edit = edit; }

    annotation::Document& doc() { return m_doc; }
    const QImage& base() const { return m_base; }

    // 文档为空时捕获当前显示图为基底（后续标注都画在它上面）。
    void ensureBase() {
        if (m_doc.count() == 0 && m_edit) m_base = m_edit->currentImage();
    }

    void apply(const annotation::Document& d) {
        m_doc = d;
        if (m_edit && !m_base.isNull()) m_edit->applyImage(m_doc.flatten(m_base));
    }

    void reset() { m_doc = annotation::Document{}; m_base = QImage(); }

    // 工作台应用后重定基线：以扁平化结果为新底图、清空矢量文档，
    // 使后续经典标注画在工作台结果之上（不再丢失其像素）。
    void rebaseTo(const QImage& image) { m_doc = annotation::Document{}; m_base = image; }

    // 撤销工作台时恢复会话快照（底图 + 矢量文档），与 displayBefore 一并复原。
    void restoreState(const QImage& base, const annotation::Document& doc) {
        m_base = base;
        m_doc = doc;
    }

private:
    janus::ui::IImageEditUiService* m_edit = nullptr;
    annotation::Document            m_doc;
    QImage                          m_base;
};

// 工作台快照命令：把扁平化结果作为单个撤销单元，并同步会话基线。
// redo 重定基线到结果（后续经典标注画在其上）；undo 恢复会话快照与原显示图。
class WorkbenchCommand final : public QUndoCommand {
public:
    WorkbenchCommand(AnnotationSession* s, janus::ui::IImageEditUiService* edit,
                     QImage baseBefore, annotation::Document docBefore,
                     QImage displayBefore, QImage after)
        : m_s(s), m_edit(edit), m_baseBefore(std::move(baseBefore)),
          m_docBefore(std::move(docBefore)), m_displayBefore(std::move(displayBefore)),
          m_after(std::move(after)) {
        setText(QStringLiteral("标注工作台"));
    }
    void redo() override {
        if (m_s) m_s->rebaseTo(m_after);
        if (m_edit) m_edit->applyImage(m_after);
    }
    void undo() override {
        if (m_s) m_s->restoreState(m_baseBefore, m_docBefore);
        if (m_edit) m_edit->applyImage(m_displayBefore);
    }

private:
    AnnotationSession*   m_s;
    janus::ui::IImageEditUiService* m_edit;
    QImage               m_baseBefore;
    annotation::Document m_docBefore;
    QImage               m_displayBefore;
    QImage               m_after;
};

// 整文档快照命令：redo/undo 切换到对应文档状态并重扁平化。
class DocCommand final : public QUndoCommand {
public:
    DocCommand(AnnotationSession* s, annotation::Document before,
               annotation::Document after, const QString& text)
        : m_s(s), m_before(std::move(before)), m_after(std::move(after)) {
        setText(text);
    }
    void undo() override { if (m_s) m_s->apply(m_before); }
    void redo() override { if (m_s) m_s->apply(m_after); }

private:
    AnnotationSession*   m_s;
    annotation::Document m_before;
    annotation::Document m_after;
};

class AnnotationPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.annotation");
        m.name      = QStringLiteral("Annotation");
        m.version   = QStringLiteral("1.0.0");
        m.author    = QStringLiteral("JanusPic");
        m.license   = QStringLiteral("Apache-2.0");
        m.abi       = QStringLiteral("janus-plugin-1.x");
        m.category  = QStringLiteral("edit");
        m.lazy      = false;
        m.load_mode = QStringLiteral("in-process");
        m.ui_anchors = {QStringLiteral("main_menu/plugins")};
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        m_ctx = ctx;
        if (!m_ctx || !m_ctx->commands() || !m_ctx->services()) return false;
        m_edit = m_ctx->services()->get<janus::ui::IImageEditUiService>();
        if (!m_edit) return false;
        m_session.setEdit(m_edit);

        registerShape(QStringLiteral("com.janus.annotation.rect"),
                      QStringLiteral("标注：矩形（框选）"),
                      QStringLiteral("Ctrl+Alt+1"), annotation::Type::Rect);
        registerShape(QStringLiteral("com.janus.annotation.ellipse"),
                      QStringLiteral("标注：椭圆（框选）"),
                      QStringLiteral("Ctrl+Alt+2"), annotation::Type::Ellipse);
        registerShape(QStringLiteral("com.janus.annotation.arrow"),
                      QStringLiteral("标注：箭头（框选）"),
                      QStringLiteral("Ctrl+Alt+3"), annotation::Type::Arrow);
        registerShape(QStringLiteral("com.janus.annotation.line"),
                      QStringLiteral("标注：直线（框选）"), QString(),
                      annotation::Type::Line);
        registerText();

        // 标注工作台：可视化多工具标注（矩形/椭圆/箭头/直线/画笔/文字 + 颜色/线宽/填充）。
        {
            janus::plugin::Command cmd;
            cmd.id      = QStringLiteral("com.janus.annotation.workbench");
            cmd.title   = QStringLiteral("标注工作台...");
            cmd.anchor  = QStringLiteral("main_menu/plugins");
            cmd.trigger = [this]() { onWorkbench(); };
            if (m_ctx->commands()->registerCommand(cmd)) m_commandIds << cmd.id;
        }

        registerSimple(QStringLiteral("com.janus.annotation.undo"),
                       QStringLiteral("撤销标注"), QStringLiteral("Ctrl+Alt+Shift+Z"),
                       [this]() { m_undo.undo(); });
        registerSimple(QStringLiteral("com.janus.annotation.redo"),
                       QStringLiteral("重做标注"), QString(),
                       [this]() { m_undo.redo(); });

        // 文档切换/关闭：标注会话与撤销栈作废。
        if (auto* bus = m_ctx->eventBus()) {
            const auto reset = [this](const QVariantMap&) {
                m_undo.clear();
                m_session.reset();
            };
            m_subs << bus->subscribe(
                QString::fromUtf8(janus::core::topics::kDocumentOpened), reset);
            m_subs << bus->subscribe(
                QString::fromUtf8(janus::core::topics::kDocumentClosed), reset);
        }
        return !m_commandIds.isEmpty();
    }

    void shutdown() override {
        if (m_ctx && m_ctx->eventBus())
            for (auto id : std::as_const(m_subs)) m_ctx->eventBus()->unsubscribe(id);
        m_subs.clear();
        if (m_ctx && m_ctx->commands())
            for (const QString& id : std::as_const(m_commandIds))
                m_ctx->commands()->unregisterCommand(id);
        m_commandIds.clear();
        m_undo.clear();
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
    void registerShape(const QString& id, const QString& title,
                       const QString& shortcut, annotation::Type type) {
        janus::plugin::Command cmd;
        cmd.id       = id;
        cmd.title    = title;
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = shortcut;
        cmd.trigger  = [this, type]() { beginShape(type); };
        if (m_ctx->commands()->registerCommand(cmd)) m_commandIds << id;
    }

    void registerText() {
        janus::plugin::Command cmd;
        cmd.id      = QStringLiteral("com.janus.annotation.text");
        cmd.title   = QStringLiteral("标注：文字（框选定位）");
        cmd.anchor  = QStringLiteral("main_menu/plugins");
        cmd.trigger = [this]() { beginText(); };
        if (m_ctx->commands()->registerCommand(cmd))
            m_commandIds << cmd.id;
    }

    void registerSimple(const QString& id, const QString& title,
                        const QString& shortcut, std::function<void()> fn) {
        janus::plugin::Command cmd;
        cmd.id       = id;
        cmd.title    = title;
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = shortcut;
        cmd.trigger  = std::move(fn);
        if (m_ctx->commands()->registerCommand(cmd)) m_commandIds << id;
    }

    void commitAdd(const annotation::Item& item) {
        m_session.ensureBase();
        const annotation::Document before = m_session.doc();
        annotation::Document after = before;
        after.add(item);
        m_undo.push(new DocCommand(&m_session, before, std::move(after),
                                   QStringLiteral("添加标注")));
    }

    // 打开标注工作台对话框；应用后把扁平化结果作为单个撤销单元压栈。
    void onWorkbench() {
        if (!m_edit) return;
        const QImage before = m_edit->currentImage();
        if (before.isNull()) return;
        annotation::AnnotationDialog dlg(before, QApplication::activeWindow());
        m_edit->adoptEditorDialog(&dlg);   // 片2:可见期品红,exec 返回析构自动回青
        if (dlg.exec() != QDialog::Accepted) return;
        const QImage after = dlg.result();
        if (after.isNull() || after == before) return;
        // 携带会话快照：应用后重定基线，撤销后复原，避免与经典矢量标注互相覆盖。
        m_undo.push(new WorkbenchCommand(&m_session, m_edit,
                                         m_session.base(), m_session.doc(), before, after));
    }

    void beginShape(annotation::Type type) {
        if (!m_edit || m_edit->currentImage().isNull()) return;
        m_edit->beginRegionSelection(0.0, [this, type](const QRect& rect) {
            if (!rect.isValid()) return;   // Esc 取消
            annotation::Item it;
            it.type = type;
            it.color = QColor(220, 30, 30);
            it.lineWidth = 3;
            if (type == annotation::Type::Arrow || type == annotation::Type::Line)
                it.points = {rect.topLeft(), rect.bottomRight()};   // 对角线为线段
            else
                it.points = {rect.topLeft(), rect.bottomRight()};   // 矩形/椭圆为对角框
            commitAdd(it);
        });
    }

    void beginText() {
        if (!m_edit || m_edit->currentImage().isNull()) return;
        bool ok = false;
        const QString text = QInputDialog::getText(
            nullptr, QStringLiteral("文字标注"), QStringLiteral("内容:"),
            QLineEdit::Normal, QString(), &ok);
        if (!ok || text.isEmpty()) return;
        m_edit->beginRegionSelection(0.0, [this, text](const QRect& rect) {
            if (!rect.isValid()) return;
            annotation::Item it;
            it.type = annotation::Type::Text;
            it.text = text;
            it.color = QColor(220, 30, 30);
            it.fontPointSize = qMax(8, rect.height());   // 框高决定字号
            it.points = {QPoint(rect.left(), rect.bottom())};   // 基线左端
            commitAdd(it);
        });
    }

    janus::core::ICoreContext*      m_ctx  = nullptr;
    janus::ui::IImageEditUiService* m_edit = nullptr;
    AnnotationSession               m_session;
    QUndoStack                      m_undo;
    QStringList                     m_commandIds;
    QList<janus::plugin::IEventBus::SubscriptionId> m_subs;
};

}  // namespace

JANUS_PLUGIN_EXPORT(AnnotationPlugin)
