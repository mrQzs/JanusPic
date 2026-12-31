#include <QCoreApplication>
#include "AiDeviceDialog.h"
#include "janus/base/ByteSizeFormat.h"
#include "janus/plugin/IThemeService.h"

#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QRadioButton>
#include <QSysInfo>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace ai_models {

using janus::ai::DeviceKind;
using janus::plugin::ThemeToken;

namespace {
// QButtonGroup 把 -1 当「自动分配」,所以用不会和显卡序号(0..63)撞上的正数。
constexpr int kAutoId = 1000;
constexpr int kCpuId = 1001;

QString megabytes(qint64 bytes) { return qtTrId("%1 MB").arg(janus::base::ceilMegabytes(bytes)); }
QString gigabytes(qint64 bytes) { return janus::base::formatGigabytes(bytes, 0, true); }
}  // namespace

AiDeviceDialog::AiDeviceDialog(PreferenceChanged changed, ThemeColor theme, QWidget* parent)
    : QDialog(parent), m_changed(std::move(changed)), m_theme(std::move(theme)) {
    setObjectName(QStringLiteral("aiDeviceDialog"));
    setWindowTitle(qtTrId("AI 推理设备"));
    setWindowFlag(Qt::WindowMaximizeButtonHint, true);
    setSizeGripEnabled(true);
    const int fh = fontMetrics().height();
    setMinimumWidth(fh * 42);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(qRound(fh * 1.2), qRound(fh * 1.0), qRound(fh * 1.2), qRound(fh * 1.1));
    root->setSpacing(qRound(fh * 0.7));

    auto* heading = new QLabel(qtTrId("用哪块硬件跑 AI"), this);
    heading->setObjectName(QStringLiteral("aiDeviceHeading"));
    QFont hf = heading->font();
    hf.setPixelSize(designPx(this, 15));
    hf.setWeight(QFont::DemiBold);
    heading->setFont(hf);
    heading->setToolTip(qtTrId("自动时优先显卡，出错会回退到 CPU；结果相同，只是速度不同。"));
    root->addWidget(heading);

    const auto banner = [this, root, fh](const QString& name, ThemeToken tone, QLabel** text) {
        auto* frame = new QFrame(this);
        frame->setObjectName(name);
        QColor soft = tokenColor(m_theme, this, tone);
        const QColor edge = soft;
        soft.setAlpha(janus::plugin::themeMode() == janus::plugin::ThemeMode::Dark ? 46 : 30);
        frame->setStyleSheet(QStringLiteral("QFrame#%1{background:%2;border:1px solid %3;border-radius:8px;}")
                                 .arg(name, soft.name(QColor::HexArgb), edge.name()));
        auto* lay = new QHBoxLayout(frame);
        lay->setContentsMargins(qRound(fh * 0.8), qRound(fh * 0.6), qRound(fh * 0.8), qRound(fh * 0.6));
        *text = new QLabel(frame);
        (*text)->setWordWrap(true);
        lay->addWidget(*text, 1);
        root->addWidget(frame);
        return frame;
    };
    m_alert = banner(QStringLiteral("aiDeviceAlert"), ThemeToken::Warning, &m_alertText);
    m_alert->setAccessibleName(qtTrId("显卡出错提示"));
    m_pack = banner(QStringLiteral("aiDevicePack"), ThemeToken::AccentCyan, &m_packText);
    m_packButton = new QPushButton(qtTrId("下载…"), m_pack);
    m_packButton->setObjectName(QStringLiteral("aiDevicePackDownload"));
    m_packButton->setAutoDefault(false);
    m_pack->layout()->addWidget(m_packButton);
    connect(m_packButton, &QPushButton::clicked, this, [this] {
        if (m_cancel) {   // 下载中:这个按钮是「取消」
            m_cancel->store(true);
            return;
        }
        if (acceptGpuRuntimeLicense(this)) startInstall();
    });

    m_list = new QFrame(this);
    m_list->setObjectName(QStringLiteral("aiDeviceList"));
    m_list->setStyleSheet(QStringLiteral("QFrame#aiDeviceList{border:1px solid %1;border-radius:8px;}"
                                         "QWidget[aiDeviceRow=\"true\"]{border-top:1px solid %1;}")
                              .arg(tokenColor(m_theme, this, ThemeToken::Hairline).name()));
    m_rows = new QVBoxLayout(m_list);
    m_rows->setContentsMargins(1, 1, 1, 1);
    m_rows->setSpacing(0);
    root->addWidget(m_list);
    m_group = new QButtonGroup(this);
    connect(m_group, &QButtonGroup::idClicked, this, [this](int id) {
        janus::ai::DevicePreference p;
        p.kind = id == kAutoId ? DeviceKind::Auto : id == kCpuId ? DeviceKind::Cpu : DeviceKind::Gpu;
        p.adapter = id < kAutoId ? id : -1;
        janus::ai::setDevicePreference(p);
        if (m_changed) m_changed(p);
        refresh();
    });

    auto* footer = new QHBoxLayout;
    footer->addStretch(1);
    auto* copy = new QPushButton(qtTrId("复制诊断信息"), this);
    copy->setObjectName(QStringLiteral("aiDeviceCopy"));
    copy->setAutoDefault(false);
    copy->setToolTip(qtTrId("诊断信息只包含设备型号、驱动版本和错误码，不含图片。"));
    connect(copy, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(diagnostics()); });
    auto* close = new QPushButton(qtTrId("关闭"), this);
    close->setObjectName(QStringLiteral("aiDeviceClose"));
    close->setProperty("janusPrimary", true);
    close->setDefault(true);
    connect(close, &QPushButton::clicked, this, &AiDeviceDialog::reject);
    footer->addWidget(copy);
    footer->addWidget(close);
    root->addLayout(footer);

    m_poll = new QTimer(this);
    m_poll->setInterval(200);
    connect(m_poll, &QTimer::timeout, this, &AiDeviceDialog::refresh);
    connect(&m_watcher, &QFutureWatcher<janus::ai::Result>::finished, this, &AiDeviceDialog::installFinished);
    m_adapters = janus::ai::gpuAdapters();
    refresh();
}

AiDeviceDialog::~AiDeviceDialog() {
    if (m_cancel) m_cancel->store(true);
    m_watcher.waitForFinished();
}

void AiDeviceDialog::reject() {
    if (m_cancel) m_cancel->store(true);
    QDialog::reject();
}

QWidget* AiDeviceDialog::addRow(const QString& name, const QString& model, const QString& sub, ThemeToken subTone,
                                const QString& chip, ThemeToken chipTone, int id, bool selectable) {
    const int fh = fontMetrics().height();
    auto* row = new QWidget(m_list);
    row->setObjectName(id == kAutoId ? QStringLiteral("aiDeviceAuto")
                       : id == kCpuId ? QStringLiteral("aiDeviceCpu") : QStringLiteral("aiDeviceGpu%1").arg(id));
    row->setAttribute(Qt::WA_StyledBackground, true);
    row->setProperty("aiDeviceRow", id != kAutoId);
    row->setMinimumHeight(qRound(fh * 3.2));
    auto* lay = new QHBoxLayout(row);
    lay->setContentsMargins(qRound(fh * 0.8), qRound(fh * 0.5), qRound(fh * 0.8), qRound(fh * 0.5));
    lay->setSpacing(qRound(fh * 0.7));
    auto* radio = new QRadioButton(row);
    radio->setObjectName(row->objectName() + QStringLiteral("Radio"));
    radio->setAccessibleName(name);
    radio->setEnabled(selectable);
    m_group->addButton(radio, id);
    lay->addWidget(radio);
    auto* text = new QVBoxLayout;
    text->setSpacing(1);
    auto* title = new QHBoxLayout;
    title->setSpacing(qRound(fh * 0.4));
    auto* nameLabel = new QLabel(name, row);
    QFont nf = nameLabel->font();
    nf.setWeight(QFont::DemiBold);
    nameLabel->setFont(nf);
    auto* modelLabel = new QLabel(model, row);
    modelLabel->setStyleSheet(QStringLiteral("color:%1;font-size:%2px;font-family:'JetBrains Mono','Cascadia Mono',Consolas;")
                                  .arg(tokenColor(m_theme, this, ThemeToken::TextFaint).name()).arg(designPx(this, 10.5)));
    title->addWidget(nameLabel);
    title->addWidget(modelLabel);
    title->addStretch(1);
    auto* subLabel = new QLabel(sub, row);
    subLabel->setObjectName(row->objectName() + QStringLiteral("Sub"));
    subLabel->setStyleSheet(QStringLiteral("color:%1;").arg(tokenColor(m_theme, this, subTone).name()));
    text->addLayout(title);
    text->addWidget(subLabel);
    lay->addLayout(text, 1);
    auto* chipLabel = new QLabel(row);
    chipLabel->setObjectName(row->objectName() + QStringLiteral("Chip"));
    chipLabel->setFixedHeight(designPx(this, 20));
    styleChip(chipLabel, chip, chipTone, m_theme, this);
    lay->addWidget(chipLabel, 0, Qt::AlignVCenter);
    m_rows->addWidget(row);
    return row;
}

void AiDeviceDialog::refresh() {
    while (QLayoutItem* item = m_rows->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            if (auto* radio = w->findChild<QRadioButton*>()) m_group->removeButton(radio);
            w->deleteLater();
        }
        delete item;
    }
    const bool packReady = janus::ai::gpuRuntimeFootprint().state == janus::ai::AssetState::Ready;
    const janus::ai::DeviceStatus status = janus::ai::deviceStatus();
    const janus::ai::DevicePreference preference = janus::ai::devicePreference();
    const janus::ai::ExecutionPlan plan = janus::ai::executionPlan();
    const bool failed = status.valid && !status.ok;

    m_alert->setVisible(failed);
    if (failed)
        m_alertText->setText(qtTrId("上次在「%1」上推理时出错（%2），已自动回退到 CPU。AI 工具仍可用，只是更慢。")
                                 .arg(status.adapterName, gpuErrorSummary(status.error)));
    m_pack->setVisible(!packReady && !m_adapters.isEmpty());
    if (m_cancel) {
        const qint64 done = m_progress->done.load(), total = m_progress->total.load();
        m_packText->setText(total > 0 ? qtTrId("正在下载显卡加速包… %1 / %2").arg(megabytes(done), megabytes(total))
                                      : qtTrId("正在准备…"));
        m_packButton->setText(qtTrId("取消"));
    } else {
        m_packText->setText(m_installError.isEmpty()
            ? qtTrId("显卡加速要先下载 Windows ML 运行库（约 %1）。").arg(megabytes(janus::ai::gpuRuntimeSpec().archive.size))
            : m_installError);
        m_packButton->setText(m_installError.isEmpty() ? qtTrId("下载…") : qtTrId("重试"));
    }

    QString current;
    ThemeToken currentTone = ThemeToken::Success;
    if (plan.gpu) {
        current = qtTrId("当前：%1 · DirectML").arg(plan.adapter.name);
    } else if (failed && preference.kind == DeviceKind::Auto) {
        current = qtTrId("当前：CPU（已回退）");
        currentTone = ThemeToken::Warning;
    } else {
        current = packReady ? qtTrId("当前：CPU") : qtTrId("当前：CPU（未装显卡加速包）");
        currentTone = ThemeToken::TextMuted;
    }
    addRow(qtTrId("自动"), qtTrId("推荐"), current, currentTone,
           failed && !plan.gpu ? qtTrId("已回退") : qtTrId("使用中"),
           failed && !plan.gpu ? ThemeToken::Warning : ThemeToken::Success, kAutoId, true);

    for (const janus::ai::GpuAdapter& a : std::as_const(m_adapters)) {
        const bool errored = failed && status.adapter == a.index;
        QString sub;
        ThemeToken subTone = ThemeToken::TextMuted;
        if (!packReady) sub = qtTrId("需要显卡加速包");
        else if (errored) {
            sub = qtTrId("上次出错 · %1").arg(QLocale().toString(status.when, QStringLiteral("MM-dd HH:mm")));
            subTone = ThemeToken::Danger;
        } else sub = a.integrated ? qtTrId("可用，但大图可能比 CPU 慢") : qtTrId("可用");
        const QString memory = a.integrated ? qtTrId("共享内存") : qtTrId("%1 显存").arg(gigabytes(a.dedicatedBytes));
        QWidget* row = addRow(a.integrated ? qtTrId("集成显卡") : qtTrId("独立显卡"),
                              QStringLiteral("%1 · DirectML · %2").arg(a.name, memory), sub, subTone,
                              !packReady ? qtTrId("未安装") : errored ? qtTrId("出错") : qtTrId("可用"),
                              !packReady ? ThemeToken::TextMuted : errored ? ThemeToken::Danger
                                         : a.integrated ? ThemeToken::TextMuted : ThemeToken::Success,
                              a.index, packReady);
        if (errored) {
            auto* retry = new QPushButton(qtTrId("重试"), row);
            retry->setObjectName(QStringLiteral("aiDeviceRetry%1").arg(a.index));
            retry->setAutoDefault(false);
            connect(retry, &QPushButton::clicked, this, [this] {
                janus::ai::clearDeviceStatus();   // 下次推理再试显卡
                refresh();
            });
            static_cast<QHBoxLayout*>(row->layout())->addWidget(retry);
        }
    }
    addRow(qtTrId("只用 CPU"), qtTrId("%1 线程").arg(QThread::idealThreadCount()), qtTrId("最稳；速度取决于处理器"),
           ThemeToken::TextMuted, qtTrId("可用"), ThemeToken::TextMuted, kCpuId, true);

    const int selected = preference.kind == DeviceKind::Auto ? kAutoId
                       : preference.kind == DeviceKind::Cpu  ? kCpuId : preference.adapter;
    if (QAbstractButton* button = m_group->button(selected)) button->setChecked(true);
    else if (QAbstractButton* fallback = m_group->button(kAutoId)) fallback->setChecked(true);
}

QString AiDeviceDialog::diagnostics() const {
    QStringList lines;
    lines << QStringLiteral("JanusPic AI device diagnostics")
          << QStringLiteral("OS: %1").arg(QSysInfo::prettyProductName())
          << QStringLiteral("Preference: %1").arg(janus::ai::devicePreferenceText(janus::ai::devicePreference()))
          << QStringLiteral("GPU runtime: Windows ML %1 (%2)")
                 .arg(janus::ai::gpuRuntimeSpec().version,
                      janus::ai::gpuRuntimeFootprint().state == janus::ai::AssetState::Ready ? QStringLiteral("installed")
                                                                                              : QStringLiteral("missing"));
    for (const janus::ai::GpuAdapter& a : m_adapters)
        lines << QStringLiteral("GPU %1: %2 · %3 MB dedicated · driver %4")
                     .arg(a.index).arg(a.name).arg(a.dedicatedBytes / (1024 * 1024)).arg(a.driverVersion);
    lines << QStringLiteral("CPU threads: %1").arg(QThread::idealThreadCount());
    const janus::ai::DeviceStatus status = janus::ai::deviceStatus();
    if (status.valid)
        lines << QStringLiteral("Last GPU run: %1 on GPU %2 at %3%4")
                     .arg(status.ok ? QStringLiteral("ok") : QStringLiteral("failed"))
                     .arg(status.adapter).arg(status.when.toString(Qt::ISODate))
                     .arg(status.ok ? QString() : QStringLiteral(" · ") + gpuErrorSummary(status.error));
    return lines.join(QLatin1Char('\n'));
}

void AiDeviceDialog::startInstall() {
    if (m_cancel) return;
    m_installError.clear();
    m_cancel = std::make_shared<std::atomic_bool>(false);
    m_progress = std::make_shared<janus::ai::InstallProgress>();
    const auto cancel = m_cancel;
    const auto progress = m_progress;
    m_watcher.setFuture(QtConcurrent::run([cancel, progress] {
        return janus::ai::installGpuRuntime(cancel.get(), {}, progress.get());
    }));
    m_poll->start();
    refresh();
}

void AiDeviceDialog::installFinished() {
    m_poll->stop();
    const janus::ai::Result result = m_watcher.result();
    m_cancel.reset();
    if (!result.succeeded() && !result.cancelled) m_installError = result.error;
    refresh();
}

}  // namespace ai_models
