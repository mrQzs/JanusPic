#include "janus/ui/MainWindow.h"

#include "janus/core/CoreContext.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"

#include <QAction>
#include <QFileDialog>
#include <QImage>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPixmap>
#include <QPointer>
#include <QScrollArea>
#include <QStatusBar>
#include <QStringList>
#include <QToolBar>

#include <algorithm>

namespace janus::ui {

MainWindow::MainWindow(janus::core::ICoreContext* ctx, QWidget* parent)
    : QMainWindow(parent), m_ctx(ctx) {
    setWindowTitle(QStringLiteral("JanusPic"));
    resize(1200, 800);

    m_imageLbl = new QLabel(this);
    m_imageLbl->setAlignment(Qt::AlignCenter);
    m_imageLbl->setBackgroundRole(QPalette::Dark);
    m_imageLbl->setText(QStringLiteral("打开一张图片以开始 (Ctrl+O)"));

    m_scroll = new QScrollArea(this);
    m_scroll->setWidget(m_imageLbl);
    m_scroll->setWidgetResizable(true);
    m_scroll->setBackgroundRole(QPalette::Dark);
    setCentralWidget(m_scroll);

    statusBar()->showMessage(QStringLiteral("就绪"));

    buildMenus();
    wireBusSubscriptions();
    wireCommandRegistry();
}

MainWindow::~MainWindow() = default;

void MainWindow::buildMenus() {
    m_fileMenu   = menuBar()->addMenu(QStringLiteral("文件(&F)"));
    m_viewMenu   = menuBar()->addMenu(QStringLiteral("视图(&V)"));
    m_pluginMenu = menuBar()->addMenu(QStringLiteral("插件(&P)"));
    m_helpMenu   = menuBar()->addMenu(QStringLiteral("帮助(&H)"));

    m_anchorMenus.insert(QStringLiteral("main_menu/file"),    m_fileMenu);
    m_anchorMenus.insert(QStringLiteral("main_menu/view"),    m_viewMenu);
    m_anchorMenus.insert(QStringLiteral("main_menu/plugins"), m_pluginMenu);
    m_anchorMenus.insert(QStringLiteral("main_menu/help"),    m_helpMenu);

    auto* openAct = m_fileMenu->addAction(QStringLiteral("打开(&O)..."));
    openAct->setShortcut(QKeySequence::Open);
    connect(openAct, &QAction::triggered, this, &MainWindow::onActionOpen);

    m_fileMenu->addSeparator();
    auto* quitAct = m_fileMenu->addAction(QStringLiteral("退出(&X)"));
    quitAct->setShortcut(QKeySequence::Quit);
    connect(quitAct, &QAction::triggered, this, &QWidget::close);

    auto* fitAct  = m_viewMenu->addAction(QStringLiteral("适应窗口"));
    fitAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_0));
    connect(fitAct, &QAction::triggered, this, &MainWindow::onActionFitToWindow);

    auto* realAct = m_viewMenu->addAction(QStringLiteral("实际大小"));
    realAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_1));
    connect(realAct, &QAction::triggered, this, &MainWindow::onActionActualSize);

    auto* aboutAct = m_helpMenu->addAction(QStringLiteral("关于"));
    connect(aboutAct, &QAction::triggered, this, &MainWindow::onActionAbout);
}

QMenu* MainWindow::ensureMenuForAnchor(const QString& anchor) {
    if (anchor.isEmpty()) return m_pluginMenu;

    if (auto it = m_anchorMenus.constFind(anchor); it != m_anchorMenus.constEnd()) {
        return *it;
    }

    const QStringList parts = anchor.split('/', Qt::SkipEmptyParts);
    if (parts.isEmpty() || parts.first() != QStringLiteral("main_menu")) {
        return m_pluginMenu;
    }
    QMenu* parent = nullptr;
    QString runningPath;
    for (int i = 0; i < parts.size(); ++i) {
        if (i == 0) { runningPath = parts.first(); continue; }
        runningPath += QLatin1Char('/');
        runningPath += parts.at(i);
        if (auto it = m_anchorMenus.constFind(runningPath); it != m_anchorMenus.constEnd()) {
            parent = *it;
        } else {
            QMenu* base = parent ? parent : m_pluginMenu;
            QMenu* sub  = base->addMenu(parts.at(i));
            m_anchorMenus.insert(runningPath, sub);
            parent = sub;
        }
    }
    return parent ? parent : m_pluginMenu;
}

void MainWindow::wireBusSubscriptions() {
    auto* bus = m_ctx ? m_ctx->eventBus() : nullptr;
    if (!bus) return;

    QPointer<MainWindow> self(this);
    auto forward = [self](const QString& topic) {
        return [self, topic](const QVariantMap& payload) {
            if (!self) return;
            QMetaObject::invokeMethod(self.data(), "onDocumentEvent",
                                      Qt::QueuedConnection,
                                      Q_ARG(QString, topic),
                                      Q_ARG(QVariantMap, payload));
        };
    };
    bus->subscribe(QString::fromUtf8(janus::core::topics::kDocumentOpened),
                   forward(QString::fromUtf8(janus::core::topics::kDocumentOpened)));
    bus->subscribe(QString::fromUtf8(janus::core::topics::kDocumentClosed),
                   forward(QString::fromUtf8(janus::core::topics::kDocumentClosed)));
    bus->subscribe(QString::fromUtf8(janus::core::topics::kDocumentError),
                   forward(QString::fromUtf8(janus::core::topics::kDocumentError)));
}

void MainWindow::wireCommandRegistry() {
    auto* reg = m_ctx ? m_ctx->commands() : nullptr;
    if (!reg) return;

    QPointer<MainWindow> self(this);
    reg->onCommandRegistered([self](const janus::plugin::Command& cmd) {
        if (!self) return;
        const QString id       = cmd.id;
        const QString title    = cmd.title.isEmpty() ? cmd.id : cmd.title;
        const QString anchor   = cmd.anchor.isEmpty() ? QStringLiteral("main_menu/plugins") : cmd.anchor;
        const QString shortcut = cmd.shortcut;
        QMetaObject::invokeMethod(self.data(),
            [self, id, title, anchor, shortcut]() {
                if (!self) return;
                QMenu* menu = self->ensureMenuForAnchor(anchor);
                auto* act = menu->addAction(title);
                if (!shortcut.isEmpty()) act->setShortcut(QKeySequence::fromString(shortcut));
                QObject::connect(act, &QAction::triggered, self.data(),
                                 [self, id]() { self->onPluginCommand(id); });
            },
            Qt::QueuedConnection);
    });
}

void MainWindow::onActionOpen() {
    if (!m_ctx || !m_ctx->document()) return;
    const QString filter = QStringLiteral("Images (*.png *.jpg *.jpeg *.bmp *.gif *.webp *.tif *.tiff)");
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("打开图片"), {}, filter);
    if (path.isEmpty()) return;
    if (!m_ctx->document()->open(path)) {
        QMessageBox::warning(this, QStringLiteral("打开失败"),
                             QStringLiteral("无法解码: %1").arg(path));
    }
}

void MainWindow::onActionFitToWindow() {
    if (!m_ctx || !m_ctx->document() || !m_ctx->document()->isOpen()) return;
    const QImage img = m_ctx->document()->currentImage();
    if (img.isNull()) return;
    const QSize avail = m_scroll->viewport()->size();
    const double sx = double(avail.width())  / std::max(1, img.width());
    const double sy = double(avail.height()) / std::max(1, img.height());
    m_zoom = std::min(sx, sy);
    renderCurrentImage(m_zoom);
}

void MainWindow::onActionActualSize() {
    m_zoom = 1.0;
    renderCurrentImage(m_zoom);
}

void MainWindow::onActionAbout() {
    QMessageBox::about(this, QStringLiteral("关于 JanusPic"),
                       QStringLiteral("JanusPic Viewer v2.0 — 微内核 + 插件化架构骨架\n"
                                      "Qt %1 / OpenCV / 本地构建").arg(QT_VERSION_STR));
}

void MainWindow::onPluginCommand(QString commandId) {
    if (m_ctx && m_ctx->commands()) m_ctx->commands()->trigger(commandId);
}

void MainWindow::onDocumentEvent(QString topic, QVariantMap payload) {
    if (topic == QString::fromUtf8(janus::core::topics::kDocumentOpened)) {
        const QString path = payload.value(QStringLiteral("path")).toString();
        setWindowTitle(QStringLiteral("JanusPic — %1").arg(path));
        statusBar()->showMessage(QStringLiteral("已打开 %1").arg(path));
        m_zoom = 1.0;
        renderCurrentImage(m_zoom);
    } else if (topic == QString::fromUtf8(janus::core::topics::kDocumentClosed)) {
        setWindowTitle(QStringLiteral("JanusPic"));
        m_imageLbl->setPixmap({});
        m_imageLbl->setText(QStringLiteral("打开一张图片以开始 (Ctrl+O)"));
    } else if (topic == QString::fromUtf8(janus::core::topics::kDocumentError)) {
        const QString message = payload.value(QStringLiteral("message")).toString();
        statusBar()->showMessage(QStringLiteral("错误: %1").arg(message), 5000);
    }
}

void MainWindow::renderCurrentImage(double zoom) {
    if (!m_ctx || !m_ctx->document() || !m_ctx->document()->isOpen()) return;
    const QImage img = m_ctx->document()->currentImage();
    if (img.isNull()) return;
    QPixmap pm = QPixmap::fromImage(img);
    if (zoom > 0.0 && std::abs(zoom - 1.0) > 1e-3) {
        pm = pm.scaled(int(img.width() * zoom), int(img.height() * zoom),
                       Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    m_imageLbl->setPixmap(pm);
    m_imageLbl->resize(pm.size());
    m_imageLbl->setText({});
}

}  // namespace janus::ui
