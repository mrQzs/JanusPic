#include "OcrDialog.h"
#include "OcrSelectDialog.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ThemeTokens.h"
#include "janus/ui/IconRepository.h"

#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QEvent>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QTimer>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <exception>
#include <utility>

namespace janus::ocr {

namespace {

bool darkPalette(const QWidget* w) {
    return w->palette().color(QPalette::Window).lightness() < 128;
}

// 状态条里的转圈:发丝轨道 + 强调环色 90° 弧,只在可见时转(规则 5)。
class OcrSpinner final : public QWidget {
public:
    explicit OcrSpinner(QWidget* parent) : QWidget(parent) {
        setFixedSize(16, 16);
        setAttribute(Qt::WA_TranslucentBackground);
        m_timer.setInterval(60);
        QObject::connect(&m_timer, &QTimer::timeout, this, [this] {
            m_angle = (m_angle + 30) % 360;
            update();
        });
    }

protected:
    void showEvent(QShowEvent*) override { m_timer.start(); }
    void hideEvent(QHideEvent*) override { m_timer.stop(); }
    void paintEvent(QPaintEvent*) override {
        const auto mode = darkPalette(this) ? plugin::ThemeMode::Dark : plugin::ThemeMode::Light;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(2, 2, -2, -2);
        p.setPen(QPen(core::tokenColor(plugin::ThemeToken::Hairline, mode), 2.4));
        p.drawEllipse(r);
        p.setPen(QPen(core::chromeColor(core::ChromeToken::AccentRing, mode), 2.4,
                      Qt::SolidLine, Qt::RoundCap));
        p.drawArc(r, (90 - m_angle) * 16, -90 * 16);
    }

private:
    QTimer m_timer;
    int    m_angle = 0;
};

// 识别中的骨架:五条圆角灰条盖住结果区(设计 B4-05 running)。
class OcrSkeleton final : public QWidget {
public:
    explicit OcrSkeleton(QWidget* parent) : QWidget(parent) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        parent->installEventFilter(this);   // 跟随结果区尺寸
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == parentWidget() && event->type() == QEvent::Resize)
            setGeometry(parentWidget()->rect());
        return false;
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), palette().color(QPalette::Base));
        const auto mode = darkPalette(this) ? plugin::ThemeMode::Dark : plugin::ThemeMode::Light;
        p.setPen(Qt::NoPen);
        p.setBrush(core::tokenColor(plugin::ThemeToken::SurfaceSunken, mode));
        static constexpr double kWidths[] = {0.92, 0.78, 0.85, 0.60, 0.72};
        const int w = width() - 28;
        int y = 12;
        for (double frac : kWidths) {
            if (y + 10 > height()) break;
            p.drawRoundedRect(QRectF(14, y, w * frac, 10), 3, 3);
            y += 22;
        }
    }
};

}  // namespace

OcrDialog::OcrDialog(const QImage& image, QWidget* parent)
    : OcrDialog(image, Backend{}, parent) {}

OcrDialog::OcrDialog(const QImage& image, Backend backend, QWidget* parent)
    : QDialog(parent), m_image(image), m_backend(std::move(backend)) {
    if (!m_backend.availableLanguages)
        m_backend.availableLanguages = &OcrEngine::availableLanguages;
    if (!m_backend.recognize)
        m_backend.recognize = &OcrEngine::recognize;
    if (!m_backend.openLanguageSettings) {
        m_backend.openLanguageSettings = [] {
            return QDesktopServices::openUrl(
                QUrl(QStringLiteral("ms-settings:regionlanguage")));
        };
    }
    if (!m_backend.onnxPackages)
        m_backend.onnxPackages = &janus::ai::ocrModelPackages;
    if (!m_backend.onnxStatus)
        m_backend.onnxStatus = [](const QString& lang) {
            return janus::ai::ocrModelStatus(lang);
        };
    if (!m_backend.onnxPendingBytes)
        m_backend.onnxPendingBytes = [](const QString& lang) {
            return janus::ai::pendingOcrDownloadBytes(lang);
        };
    if (!m_backend.onnxInstall)
        m_backend.onnxInstall = [](const QString& lang, const std::atomic_bool* cancel,
                                   janus::ai::InstallProgress* progress) {
            return janus::ai::installOcrModel(lang, cancel, {}, progress);
        };
    if (!m_backend.onnxRecognize)
        m_backend.onnxRecognize = [](const QImage& img, const QString& lang,
                                     const std::atomic_bool* cancel) -> OcrResult {
            const auto r = janus::ai::recognizeWithLocalModel(img, lang, cancel);
            if (r.cancelled) return {{}, {}, {}, true};
            if (!r.succeeded()) return {{}, {}, r.error};
            OcrResult out;
            out.text = r.text;
            for (const auto& line : r.lines) {
                OcrLine l;
                l.text = line.text;
                l.words.push_back({line.text, line.bounds});
                out.lines.push_back(std::move(l));
            }
            return out;
        };
    setObjectName(QStringLiteral("ocrDialog"));
    setWindowTitle(qtTrId("提取文字（OCR）"));
    const int fh = fontMetrics().height();
    resize(fh * 48, fh * 30);   // B4-05:约 820 宽
    // 平时一次只跑一个识别;多留一个线程给「30 秒没响应」后的重试,卡住的那次不挡它。
    m_pool.setMaxThreadCount(2);
    m_watchdog = new QTimer(this);
    m_watchdog->setSingleShot(true);
    m_watchdog->setInterval(m_backend.responseTimeoutMs);
    connect(m_watchdog, &QTimer::timeout, this, [this] {
        if (m_state != State::Recognizing) return;
        if (m_engineMode == EngineMode::LocalOnnx) {
            if (m_activeCancel) m_activeCancel->store(true, std::memory_order_release);
            ++m_runGeneration;
            applyResult({{}, {}, qtTrId("本地 ONNX 识别超时，已中止后台进程，可以重试。")});
            return;
        }
        // 晚到的结果仍会经 watcher 送达并覆盖这条失败(那时就是识别成功了)。
        applyResult({{}, {}, qtTrId("OCR 识别失败：识别引擎 30 秒内没有响应。")
                                 + QLatin1Char(' ')
                                 + qtTrId("可以重试；如果反复失败，请到 设置 → 时间和语言 → 语言和区域 检查语言包是否完整。")});
    });

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(qRound(fh * 1.1), qRound(fh * 0.9), qRound(fh * 1.1), qRound(fh * 0.9));
    root->setSpacing(qRound(fh * 0.7));

    // 第一行:引擎切换 + 识别语言 + 下拉 + 主按钮,右侧 重新检测 / 安装语言组件 / 下载本地模型。
    auto* controls = new QHBoxLayout;
    controls->setSpacing(qRound(fh * 0.5));
    m_engine = new QComboBox(this);
    m_engine->setObjectName(QStringLiteral("ocrEngine"));
    m_engine->setAccessibleName(qtTrId("识别引擎"));
    m_engine->addItem(qtTrId("Windows 系统 OCR"), int(EngineMode::WindowsOcr));
    m_engine->addItem(qtTrId("本地 ONNX 模型（PP-OCRv4）"), int(EngineMode::LocalOnnx));
    controls->addWidget(m_engine);

    auto* langLabel = new QLabel(qtTrId("识别语言"), this);
    QFont strong = langLabel->font();
    strong.setWeight(QFont::DemiBold);
    langLabel->setFont(strong);
    controls->addWidget(langLabel);
    m_language = new QComboBox(this);
    m_language->setObjectName(QStringLiteral("ocrLanguage"));
    m_language->setMinimumWidth(fh * 10);
    m_language->setAccessibleName(qtTrId("识别语言"));
    controls->addWidget(m_language);
    m_recognize = new QPushButton(qtTrId("开始识别"), this);
    m_recognize->setObjectName(QStringLiteral("ocrRecognize"));
    m_recognize->setProperty("janusPrimary", true);
    m_recognize->setAutoDefault(false);
    controls->addWidget(m_recognize);
    m_downloadModel = new QPushButton(qtTrId("下载模型…"), this);
    m_downloadModel->setObjectName(QStringLiteral("ocrDownloadModel"));
    m_downloadModel->setAutoDefault(false);
    m_downloadModel->hide();
    controls->addWidget(m_downloadModel);
    m_cancelBtn = new QPushButton(qtTrId("取消"), this);
    m_cancelBtn->setObjectName(QStringLiteral("ocrCancelAction"));
    m_cancelBtn->setAutoDefault(false);
    m_cancelBtn->hide();
    controls->addWidget(m_cancelBtn);
    controls->addStretch(1);
    m_refresh = new QPushButton(qtTrId("重新检测语言包"), this);
    m_refresh->setObjectName(QStringLiteral("ocrRefreshLanguages"));
    m_refresh->setAutoDefault(false);
    m_refresh->setIcon(janus::ui::IconRepository::icon(
        QStringLiteral("refresh"), palette().color(QPalette::ButtonText), 14));
    controls->addWidget(m_refresh);
    m_install = new QPushButton(qtTrId("安装语言组件…"), this);
    m_install->setObjectName(QStringLiteral("ocrInstallLanguage"));
    m_install->setAutoDefault(false);
    // 设计稿的分步安装说明不上界面(规则 6),留给读屏与悬停提示。
    m_install->setToolTip(qtTrId("在 Windows 设置中添加所需语言并安装其语言组件，完成后返回此窗口点击“重新检测语言包”。"));
    m_install->setAccessibleDescription(m_install->toolTip());
    controls->addWidget(m_install);
    root->addLayout(controls);

    // 状态条:按语气上色,左侧图标(识别中为转圈)。
    m_msgBar = new QFrame(this);
    m_msgBar->setObjectName(QStringLiteral("ocrMessage"));
    m_msgBar->setProperty("janusMsg", QStringLiteral("info"));
    auto* msgRow = new QHBoxLayout(m_msgBar);
    msgRow->setContentsMargins(12, 9, 12, 9);
    msgRow->setSpacing(10);
    m_msgIcon = new QLabel(m_msgBar);
    m_msgIcon->setFixedSize(16, 16);
    msgRow->addWidget(m_msgIcon, 0, Qt::AlignTop);
    m_spinner = new OcrSpinner(m_msgBar);
    m_spinner->hide();
    msgRow->addWidget(m_spinner, 0, Qt::AlignTop);
    m_status = new QLabel(m_msgBar);
    m_status->setObjectName(QStringLiteral("ocrStatus"));
    m_status->setWordWrap(true);
    msgRow->addWidget(m_status, 1);
    root->addWidget(m_msgBar);
    setMessage(Tone::Lock, qtTrId("所有识别均在本机离线完成。"));

    m_text = new QPlainTextEdit(this);
    m_text->setObjectName(QStringLiteral("ocrText"));
    m_text->setPlaceholderText(qtTrId("识别出的文字将显示在这里。"));
    m_text->setAccessibleName(qtTrId("识别结果"));
    QFont textFont = m_text->font();
    textFont.setPixelSize(14);
    m_text->setFont(textFont);
    root->addWidget(m_text, 1);
    m_skeleton = new OcrSkeleton(m_text->viewport());
    m_skeleton->hide();

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(qRound(fh * 0.5));
    // B4-T1:识别出文字后,可以回到图上直接框选要的那几行。
    m_selectOnImage = new QPushButton(qtTrId("在图上选择…"), this);
    m_selectOnImage->setObjectName(QStringLiteral("ocrSelectOnImage"));
    m_selectOnImage->setAutoDefault(false);
    m_selectOnImage->setEnabled(false);
    buttons->addWidget(m_selectOnImage);
    buttons->addStretch(1);
    m_save = new QPushButton(qtTrId("保存 TXT…"), this);
    m_save->setObjectName(QStringLiteral("ocrSave"));
    m_save->setAutoDefault(false);
    buttons->addWidget(m_save);
    m_copy = new QPushButton(qtTrId("复制文字"), this);
    m_copy->setObjectName(QStringLiteral("ocrCopy"));
    m_copy->setProperty("janusPrimary", true);
    m_copy->setAutoDefault(false);
    buttons->addWidget(m_copy);
    m_copy->setEnabled(false);
    m_save->setEnabled(false);
    root->addLayout(buttons);

    connect(m_engine, qOverload<int>(&QComboBox::currentIndexChanged), this,
            &OcrDialog::onEngineChanged);
    connect(m_language, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
        if (m_engineMode == EngineMode::LocalOnnx && m_state != State::Recognizing && !m_downloadingModel)
            refreshLanguages();
    });
    connect(m_recognize, &QPushButton::clicked, this,
            &OcrDialog::startRecognition);
    connect(m_downloadModel, &QPushButton::clicked, this,
            &OcrDialog::startModelDownload);
    connect(m_cancelBtn, &QPushButton::clicked, this,
            &OcrDialog::cancelActiveOperation);
    connect(m_refresh, &QPushButton::clicked, this,
            &OcrDialog::refreshLanguages);
    connect(m_install, &QPushButton::clicked, this, [this]() {
        if (m_state == State::Recognizing) return;
        // Opening Windows Settings is always an explicit user action. This
        // plugin does not fetch models or install Windows components itself.
        if (!m_backend.openLanguageSettings()) {
            setMessage(Tone::Warning, qtTrId("无法打开 Windows 设置，请手动打开“设置 → 时间和语言 → 语言和区域”，安装语言组件后重新检测。"));
        }
    });
    connect(m_copy, &QPushButton::clicked, this, [this]() {
        QApplication::clipboard()->setText(m_text->toPlainText());
    });
    connect(m_save, &QPushButton::clicked, this, &OcrDialog::saveText);
    connect(m_selectOnImage, &QPushButton::clicked, this, [this] {
        auto* select = new OcrSelectDialog(m_image, m_lines, this);
        select->setAttribute(Qt::WA_DeleteOnClose);
        select->show();
    });
    connect(m_text, &QPlainTextEdit::textChanged, this,
            &OcrDialog::updateControls);
    connect(&m_watcher, &QFutureWatcher<OcrResult>::finished, this, [this]() {
        m_watchdog->stop();
        if (m_downloadingModel || m_activeRunGen != m_runGeneration) return;
        applyResult(m_watcher.result());
    });
    m_downloadPoll = new QTimer(this);
    m_downloadPoll->setInterval(120);
    connect(m_downloadPoll, &QTimer::timeout, this, [this]() {
        if (!m_downloadingModel || !m_downloadProgress) return;
        const auto phase = static_cast<janus::ai::InstallPhase>(
            m_downloadProgress->phase.load(std::memory_order_relaxed));
        const qint64 done = m_downloadProgress->done.load(std::memory_order_relaxed);
        const qint64 total = m_downloadProgress->total.load(std::memory_order_relaxed);
        if (phase == janus::ai::InstallPhase::Verifying) {
            setMessage(Tone::Busy, qtTrId("正在校验 OCR 模型 SHA-256…"));
        } else if (total > 0) {
            const int pct = qBound(0, int(done * 100 / total), 100);
            setMessage(Tone::Busy, qtTrId("正在下载本地 OCR 模型… %1%").arg(pct));
        } else {
            setMessage(Tone::Busy, qtTrId("正在准备本地 OCR 模型…"));
        }
    });
    connect(&m_downloadWatcher, &QFutureWatcher<janus::ai::Result>::finished, this, [this]() {
        m_downloadPoll->stop();
        m_downloadingModel = false;
        const janus::ai::Result res = m_downloadWatcher.result();
        if (res.cancelled) {
            refreshLanguages();
            setMessage(Tone::Info, qtTrId("已取消下载本地 OCR 模型。"));
            updateControls();
            return;
        }
        if (!res.succeeded()) {
            refreshLanguages();
            m_state = State::Error;
            setMessage(Tone::Danger, res.error);
            updateControls();
            return;
        }
        refreshLanguages();
    });

    refreshLanguages();
    if (m_hasLanguages) startRecognition();
}

OcrDialog::~OcrDialog() {
    if (m_activeCancel) m_activeCancel->store(true, std::memory_order_release);
    m_downloadWatcher.disconnect();
    m_watcher.disconnect();
    m_downloadWatcher.cancel();
    m_watcher.cancel();
    m_pool.clear();
    m_pool.waitForDone();
}

void OcrDialog::setMessage(Tone tone, const QString& text) {
    const auto mode = darkPalette(this) ? plugin::ThemeMode::Dark : plugin::ThemeMode::Light;
    QString bar = QStringLiteral("info");
    QString icon;
    QColor color = core::tokenColor(plugin::ThemeToken::TextMuted, mode);
    switch (tone) {
        case Tone::Info:    icon = QStringLiteral("info"); break;
        case Tone::Lock:    icon = QStringLiteral("lock"); break;
        case Tone::Busy:    break;
        case Tone::Success:
            bar = QStringLiteral("success");
            icon = QStringLiteral("check");
            color = core::tokenColor(plugin::ThemeToken::Success, mode);
            break;
        case Tone::Warning:
            bar = QStringLiteral("warning");
            icon = QStringLiteral("alert");
            color = core::tokenColor(plugin::ThemeToken::Warning, mode);
            break;
        case Tone::Danger:
            bar = QStringLiteral("danger");
            icon = QStringLiteral("x-circle");
            color = core::tokenColor(plugin::ThemeToken::Danger, mode);
            break;
    }
    if (m_msgBar->property("janusMsg").toString() != bar) {
        m_msgBar->setProperty("janusMsg", bar);
        m_msgBar->style()->unpolish(m_msgBar);
        m_msgBar->style()->polish(m_msgBar);
    }
    m_spinner->setVisible(tone == Tone::Busy);
    m_msgIcon->setVisible(tone != Tone::Busy);
    if (!icon.isEmpty())
        m_msgIcon->setPixmap(janus::ui::IconRepository::pixmap(icon, color, 16));
    m_status->setText(text);
}

void OcrDialog::closeEvent(QCloseEvent* event) {
    if (refuseCloseWhileBusy()) {
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

void OcrDialog::reject() {
    if (refuseCloseWhileBusy()) return;
    QDialog::reject();
}

bool OcrDialog::refuseCloseWhileBusy() {
    if (m_downloadingModel || m_downloadWatcher.isRunning()) {
        setMessage(Tone::Busy, qtTrId("正在下载本地 OCR 模型，请先取消或等待完成…"));
        return true;
    }
    if (m_state == State::Recognizing) {
        setMessage(Tone::Busy, qtTrId("正在识别，请稍候…"));
        return true;
    }
    // 超时报了失败,但引擎那次调用还没返回:析构要等它,现在关会把整个程序卡住。
    if (m_watcher.isRunning()) {
        setMessage(Tone::Danger, qtTrId("识别引擎还没有退出，暂时不能关闭；可以先重试。"));
        return true;
    }
    return false;
}

void OcrDialog::onEngineChanged(int) {
    if (m_state == State::Recognizing || m_downloadingModel) return;
    const auto mode = static_cast<EngineMode>(m_engine->currentData().toInt());
    if (mode == m_engineMode) return;
    m_engineMode = mode;
    refreshLanguages();
}

bool OcrDialog::reloadLanguages() {
    const QString selected = m_language->currentData().toString();
    const QSignalBlocker blocker(m_language);
    m_language->clear();

    if (m_engineMode == EngineMode::LocalOnnx) {
        const auto pkgs = m_backend.onnxPackages ? m_backend.onnxPackages() : QVector<janus::ai::OcrModelPackage>{};
        for (const auto& pkg : pkgs) {
            m_language->addItem(
                QStringLiteral("%1 (%2)").arg(pkg.displayName, pkg.languageTag),
                pkg.languageTag);
        }
        const int preserved = m_language->findData(selected);
        m_language->setCurrentIndex(preserved >= 0 ? preserved : 0);
        const QString activeTag = m_language->currentData().toString();
        const auto st = (!activeTag.isEmpty() && m_backend.onnxStatus)
            ? m_backend.onnxStatus(activeTag)
            : janus::ai::Status{false, {}};
        m_hasLanguages = st.available;
        return preserved >= 0 || selected.isEmpty();
    }

    m_language->addItem(qtTrId("自动"), QString{});
    for (const OcrLanguage& language : m_backend.availableLanguages()) {
        m_language->addItem(
            QStringLiteral("%1 (%2)").arg(language.displayName, language.tag),
            language.tag);
    }
    const int preserved = m_language->findData(selected);
    m_language->setCurrentIndex(preserved >= 0 ? preserved : 0);
    m_hasLanguages = m_language->count() > 1;
    return preserved >= 0;
}

void OcrDialog::refreshLanguages() {
    if (m_state == State::Recognizing || m_downloadingModel) return;
    const bool preserved = reloadLanguages();
    m_state = m_hasLanguages ? State::Ready : State::NeedsLanguage;

    if (m_engineMode == EngineMode::LocalOnnx) {
        const QString tag = m_language->currentData().toString();
        const auto st = m_backend.onnxStatus ? m_backend.onnxStatus(tag) : janus::ai::Status{};
        const qint64 pending = m_backend.onnxPendingBytes ? m_backend.onnxPendingBytes(tag) : 0;
        const auto pkg = janus::ai::ocrModelPackage(tag);
        if (st.available) {
            setMessage(Tone::Success, st.message.isEmpty()
                ? qtTrId("本地 ONNX 模型已就绪，将在隔离进程中离线识别。")
                : st.message);
        } else {
            const qint64 mb = (pending + 999999) / 1000000;
            const QString info = pkg
                ? qtTrId("本地模型未安装（%1 · %2 许可，需下载约 %3 MB，SHA-256 校验后离线运行）。")
                      .arg(pkg->modelName, pkg->license).arg(mb)
                : st.message;
            setMessage(Tone::Warning, info);
        }
        updateControls();
        return;
    }

    if (!m_hasLanguages)
        setMessage(Tone::Warning, qtTrId("未检测到可用的 Windows OCR 语言包。请安装语言组件后重新检测。"));
    else if (!preserved)
        setMessage(Tone::Warning, qtTrId("所选语言包已不可用，请选择可用语言后重试。"));
    else
        setMessage(Tone::Success, qtTrId("已检测到 %1 个 OCR 语言包，可在本机离线识别。")
                                      .arg(m_language->count() - 1));
    updateControls();
}

void OcrDialog::updateControls() {
    const bool busy = m_state == State::Recognizing || m_downloadingModel;
    const bool onnx = m_engineMode == EngineMode::LocalOnnx;
    m_engine->setEnabled(!busy);
    m_language->setEnabled(!busy && (onnx ? m_language->count() > 0 : m_hasLanguages));
    m_recognize->setEnabled(!busy && m_hasLanguages && !m_image.isNull());
    m_refresh->setVisible(!onnx);
    m_install->setVisible(!onnx);
    m_refresh->setEnabled(!busy);
    m_install->setEnabled(!busy);
    m_downloadModel->setVisible(onnx && !m_hasLanguages);
    m_downloadModel->setEnabled(!busy && m_language->count() > 0);
    m_cancelBtn->setVisible(busy && (m_downloadingModel || onnx));
    m_cancelBtn->setEnabled(busy);
    m_recognize->setText(m_state == State::Recognizing ? qtTrId("识别中…")
                         : m_state == State::Error && m_ranOnce ? qtTrId("重试")
                         : m_ranOnce ? qtTrId("重新识别") : qtTrId("开始识别"));
    m_skeleton->setVisible(m_state == State::Recognizing);
    if (m_state == State::Recognizing) m_skeleton->setGeometry(m_text->viewport()->rect());
    m_text->setReadOnly(m_state == State::Recognizing);
    const bool hasText = !m_text->toPlainText().trimmed().isEmpty();
    m_copy->setEnabled(!busy && hasText);
    m_save->setEnabled(!busy && hasText);
    m_selectOnImage->setEnabled(!busy && !m_lines.isEmpty());
}

void OcrDialog::startModelDownload() {
    if (m_downloadingModel || m_state == State::Recognizing || m_engineMode != EngineMode::LocalOnnx)
        return;
    const QString tag = m_language->currentData().toString();
    if (tag.isEmpty() || !m_backend.onnxInstall) return;

    m_downloadingModel = true;
    if (m_activeCancel) m_activeCancel->store(true, std::memory_order_release);
    ++m_runGeneration;
    m_activeCancel = std::make_shared<std::atomic_bool>(false);
    m_downloadProgress = std::make_shared<janus::ai::InstallProgress>();
    updateControls();
    setMessage(Tone::Busy, qtTrId("正在下载本地 OCR 模型…"));
    m_downloadPoll->start();

    const auto installFn = m_backend.onnxInstall;
    const auto cancel = m_activeCancel;
    const auto progress = m_downloadProgress;
    m_downloadWatcher.setFuture(QtConcurrent::run(&m_pool, [tag, installFn, cancel, progress]() {
        try {
            return installFn(tag, cancel.get(), progress.get());
        } catch (const std::exception& e) {
            return janus::ai::Result{qtTrId("OCR 模型下载失败：%1").arg(QString::fromUtf8(e.what()))};
        } catch (...) {
            return janus::ai::Result{qtTrId("OCR 模型下载失败。")};
        }
    }));
}

void OcrDialog::cancelActiveOperation() {
    if (m_activeCancel) m_activeCancel->store(true, std::memory_order_release);
    if (m_downloadingModel)
        setMessage(Tone::Busy, qtTrId("正在取消下载…"));
    else if (m_state == State::Recognizing)
        setMessage(Tone::Busy, qtTrId("正在取消本地 OCR 识别…"));
}

void OcrDialog::startRecognition() {
    if (m_state == State::Recognizing || m_downloadingModel) return;
    if (m_image.isNull()) {
        applyResult({{}, {}, qtTrId("没有可识别的图片。")});
        return;
    }

    // A language pack or local model can change while the dialog stays open.
    const QString selected = m_language->currentData().toString();
    refreshLanguages();
    if (!m_hasLanguages
        || selected != m_language->currentData().toString()) return;

    const QImage image = m_image;
    const QString language = m_language->currentData().toString();
    const bool onnx = m_engineMode == EngineMode::LocalOnnx;
    const auto recognizeWin = m_backend.recognize;
    const auto recognizeOnnx = m_backend.onnxRecognize;
    if (m_activeCancel) m_activeCancel->store(true, std::memory_order_release);
    m_activeRunGen = ++m_runGeneration;
    m_activeCancel = std::make_shared<std::atomic_bool>(false);
    const auto cancel = m_activeCancel;

    m_state = State::Recognizing;
    m_ranOnce = true;
    updateControls();
    setMessage(Tone::Busy, onnx ? qtTrId("正在隔离进程中运行本地 ONNX 识别…") : qtTrId("正在离线识别…"));
    const int watchdogMs = (onnx && m_backend.responseTimeoutMs == 30000)
        ? 120000 : m_backend.responseTimeoutMs;
    m_watchdog->start(watchdogMs);
    m_watcher.setFuture(QtConcurrent::run(&m_pool, [image, language, onnx, recognizeWin, recognizeOnnx, cancel]() {
        janus::base::HeavyWorkPermit permit;
        try {
            if (onnx) return recognizeOnnx(image, language, cancel.get());
            return recognizeWin(image, language);
        } catch (const std::exception& e) {
            return OcrResult{{}, {}, qtTrId("OCR 识别失败：%1")
                .arg(QString::fromUtf8(e.what()))};
        } catch (...) {
            return OcrResult{{}, {}, qtTrId("OCR 识别失败。")};
        }
    }));
}

void OcrDialog::applyResult(const OcrResult& result) {
    if (result.cancelled) {
        m_state = State::Ready;
        setMessage(Tone::Info, qtTrId("已取消识别。"));
        updateControls();
        return;
    }
    if (!result.ok()) {
        // Keep any edited text on failure. Retesting the language inventory
        // also turns a removed-pack failure into an actionable setup state.
        m_state = State::Error;
        refreshLanguages();
        if (m_hasLanguages) {
            m_state = State::Error;
            setMessage(Tone::Danger, result.error);
        }
        updateControls();
        return;
    }

    m_state = State::Ready;
    m_lines = result.lines;
    m_text->setPlainText(result.text);
    const bool hasText = !result.text.trimmed().isEmpty();
    updateControls();
    if (hasText)
        setMessage(Tone::Success, qtTrId("识别完成：%1 行。数据未离开本机。").arg(result.lines.size()));
    else
        setMessage(Tone::Info, qtTrId("识别完成，但没有发现文字。"));
}

void OcrDialog::saveText() {
    const QString path = QFileDialog::getSaveFileName(
        this, qtTrId("保存 OCR 文字"), QStringLiteral("ocr.txt"),
        qtTrId("文本文件 (*.txt)"));
    if (path.isEmpty()) return;

    const QByteArray text = m_text->toPlainText().toUtf8();
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)
        || file.write(text) != text.size()
        || !file.commit()) {
        QMessageBox::warning(this, qtTrId("保存 OCR 文字"),
                             qtTrId("无法保存文件：%1").arg(path));
    }
}

}  // namespace janus::ocr
