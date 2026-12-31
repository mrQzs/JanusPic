#include "AiModelsDialog.h"

#include "janus/base/ByteSizeFormat.h"

#include <QApplication>
#include <QDir>
#include <QEventLoop>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace ai_models {

using janus::ai::AssetState;
using janus::ai::ModelId;
using janus::plugin::ThemeToken;

// 占用条:各段按字节数占「全部装齐」的比例,空着的部分就是还没下载的。
class AiUsageBar final : public QWidget {
public:
    explicit AiUsageBar(QWidget* parent) : QWidget(parent) { setFixedHeight(10); }
    void setSegments(QVector<QPair<double, QColor>> segments, QColor track) {
        m_segments = std::move(segments);
        m_track = track;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(rect()), height() / 2.0, height() / 2.0);
        p.setClipPath(clip);
        p.fillRect(rect(), m_track);
        double x = 0;
        for (const auto& [fraction, color] : m_segments) {
            const double w = fraction * width();
            p.fillRect(QRectF(x, 0, w, height()), color);
            x += w;
        }
    }

private:
    QVector<QPair<double, QColor>> m_segments;
    QColor m_track;
};

namespace {

QString megabytes(qint64 bytes) {
    return qtTrId("%1 MB").arg(janus::base::ceilMegabytes(bytes));
}

QString defaultRoot() {
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/models");
}

// 行号:0 共享运行库,1..N 模型,N+1 显卡加速运行库(B7-T3)。
int gpuRow() { return int(janus::ai::allModels().size()) + 1; }

QString rowName(int index) {
    if (index == 0) return qtTrId("共享运行库");
    if (index == gpuRow()) return qtTrId("显卡加速运行库");
    switch (janus::ai::allModels().at(index - 1)) {
    case ModelId::GeneralMatting:  return qtTrId("通用复杂背景");
    case ModelId::PortraitMatting: return qtTrId("人像发丝");
    case ModelId::SuperResolution: return qtTrId("AI 超分辨率");
    case ModelId::Inpainting:      return qtTrId("AI 消除");
    }
    return {};
}

QString rowPurpose(int index) {
    if (index == 0) return qtTrId("所有 AI 工具共用，只装一次");
    if (index == gpuRow()) return qtTrId("用显卡跑 AI 工具，可选");
    switch (janus::ai::allModels().at(index - 1)) {
    case ModelId::GeneralMatting:  return qtTrId("抠图 · 复杂背景");
    case ModelId::PortraitMatting: return qtTrId("抠图 · 人像");
    case ModelId::SuperResolution: return qtTrId("用于 2× / 4×");
    case ModelId::Inpainting:      return qtTrId("消除画笔");
    }
    return {};
}

qint64 expectedBytes(int index) {
    if (index > 0 && index < gpuRow()) return janus::ai::modelSpec(janus::ai::allModels().at(index - 1)).asset.size;
    qint64 total = 0;
    for (const auto& asset : (index == 0 ? janus::ai::runtimeSpec() : janus::ai::gpuRuntimeSpec()).files)
        total += asset.size;
    return total;
}

janus::ai::Footprint footprint(int index) {
    if (index == 0) return janus::ai::runtimeFootprint();
    if (index == gpuRow()) return janus::ai::gpuRuntimeFootprint();
    return janus::ai::modelFootprint(janus::ai::allModels().at(index - 1));
}

QLabel* monoLabel(QWidget* parent) {
    auto* label = new QLabel(parent);
    label->setStyleSheet(QStringLiteral("font-family:'JetBrains Mono','Cascadia Mono',Consolas;"));
    return label;
}

}  // namespace

AiModelsDialog::AiModelsDialog(RootChanged rootChanged, ThemeColor themeColor, QWidget* parent)
    : QDialog(parent), m_rootChanged(std::move(rootChanged)), m_themeColor(std::move(themeColor)) {
    setObjectName(QStringLiteral("aiModelsDialog"));
    setWindowTitle(qtTrId("AI 模型"));
    setWindowFlag(Qt::WindowMaximizeButtonHint, true);
    setSizeGripEnabled(true);
    setAccessibleDescription(qtTrId("模型和共享运行库都放在本机；删除后用到时会重新提示下载。"));
    const int fh = fontMetrics().height();
    setMinimumWidth(fh * 50);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(qRound(fh * 1.2), qRound(fh * 1.0), qRound(fh * 1.2), qRound(fh * 1.1));
    root->setSpacing(qRound(fh * 0.7));

    auto* heading = new QLabel(qtTrId("本机 AI 模型"), this);
    heading->setObjectName(QStringLiteral("aiModelsHeading"));
    QFont hf = heading->font();
    hf.setPixelSize(px(15));
    hf.setWeight(QFont::DemiBold);
    heading->setFont(hf);
    heading->setToolTip(accessibleDescription());
    root->addWidget(heading);

    m_bar = new AiUsageBar(this);
    m_bar->setObjectName(QStringLiteral("aiModelsUsageBar"));
    root->addWidget(m_bar);
    auto* legend = new QHBoxLayout;
    legend->setSpacing(qRound(fh * 1.0));
    const ThemeToken tones[3] = {ThemeToken::AccentCyan, ThemeToken::Success, ThemeToken::Warning};
    for (int i = 0; i < 3; ++i) {
        m_legend[i] = new QLabel(this);
        m_legend[i]->setObjectName(QStringLiteral("aiModelsLegend%1").arg(i));
        m_legend[i]->setTextFormat(Qt::RichText);
        m_legend[i]->setProperty("legendColor", color(tones[i]));
        legend->addWidget(m_legend[i]);
    }
    legend->addStretch(1);
    m_usageText = monoLabel(this);
    m_usageText->setObjectName(QStringLiteral("aiModelsUsageText"));
    legend->addWidget(m_usageText);
    root->addLayout(legend);
    root->addSpacing(qRound(fh * 0.3));

    auto* list = new QFrame(this);
    list->setObjectName(QStringLiteral("aiModelsList"));
    list->setStyleSheet(QStringLiteral("QFrame#aiModelsList{border:1px solid %1;border-radius:8px;}"
                                       "QWidget[aiModelRow=\"true\"]{border-top:1px solid %1;}")
                            .arg(color(ThemeToken::Hairline).name()));
    auto* rows = new QVBoxLayout(list);
    rows->setContentsMargins(1, 1, 1, 1);
    rows->setSpacing(0);
    for (int i = 0; i <= gpuRow(); ++i) {
        m_rows.push_back(addRow(i));
        rows->addWidget(m_rows.back().widget);
    }
    root->addWidget(list);

    auto* footer = new QHBoxLayout;
    footer->setSpacing(qRound(fh * 0.6));
    m_location = monoLabel(this);
    m_location->setObjectName(QStringLiteral("aiModelsLocation"));
    m_location->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_location->setMinimumWidth(fh * 10);
    footer->addWidget(m_location, 1);
    const auto footButton = [this, footer](const QString& text, const QString& name) {
        auto* button = new QPushButton(text, this);
        button->setObjectName(name);
        button->setAutoDefault(false);
        footer->addWidget(button);
        return button;
    };
    m_clean = footButton(QString(), QStringLiteral("aiModelsClean"));
    connect(m_clean, &QPushButton::clicked, this, [this] {
        janus::ai::removeLeftovers();
        refresh();
    });
    m_move = footButton(qtTrId("更改位置…"), QStringLiteral("aiModelsMove"));
    connect(m_move, &QPushButton::clicked, this, &AiModelsDialog::changeLocation);
    auto* close = footButton(qtTrId("关闭"), QStringLiteral("aiModelsClose"));
    close->setProperty("janusPrimary", true);
    close->setDefault(true);
    connect(close, &QPushButton::clicked, this, &AiModelsDialog::reject);
    root->addLayout(footer);

    m_poll = new QTimer(this);
    m_poll->setInterval(200);
    connect(m_poll, &QTimer::timeout, this, [this] { if (m_runningRow >= 0) fillRow(m_runningRow); });
    connect(&m_watcher, &QFutureWatcher<janus::ai::Result>::finished, this, &AiModelsDialog::installFinished);
    refresh();
}

AiModelsDialog::~AiModelsDialog() {
    if (m_cancel) m_cancel->store(true);
    m_watcher.waitForFinished();
}

void AiModelsDialog::reject() {
    if (m_cancel) m_cancel->store(true);   // 关窗即取消下载;下载到一半的文件不会被装上
    QDialog::reject();
}

QColor AiModelsDialog::color(ThemeToken token) const { return tokenColor(m_themeColor, this, token); }

int AiModelsDialog::px(qreal design) const { return designPx(this, design); }

AiModelsDialog::Row AiModelsDialog::addRow(int index) {
    const int fh = fontMetrics().height();
    Row row;
    row.widget = new QWidget(this);
    row.widget->setObjectName(QStringLiteral("aiModelRow%1").arg(index));
    row.widget->setAttribute(Qt::WA_StyledBackground, true);
    row.widget->setProperty("aiModelRow", index > 0);
    row.widget->setMinimumHeight(qRound(fh * 3.2));
    auto* lay = new QHBoxLayout(row.widget);
    lay->setContentsMargins(qRound(fh * 0.8), qRound(fh * 0.5), qRound(fh * 0.8), qRound(fh * 0.5));
    lay->setSpacing(qRound(fh * 0.8));
    auto* text = new QVBoxLayout;
    text->setSpacing(1);
    auto* title = new QHBoxLayout;
    title->setSpacing(qRound(fh * 0.4));
    row.name = new QLabel(rowName(index), row.widget);
    QFont nf = row.name->font();
    nf.setWeight(QFont::DemiBold);
    row.name->setFont(nf);
    row.model = new QLabel(index == 0 ? QStringLiteral("ONNX Runtime ") + janus::ai::runtimeSpec().version
                           : index == gpuRow() ? QStringLiteral("Windows ML ") + janus::ai::gpuRuntimeSpec().version
                                      : janus::ai::modelSpec(janus::ai::allModels().at(index - 1)).name,
                           row.widget);
    row.model->setStyleSheet(QStringLiteral("color:%1;font-size:%2px;font-family:'JetBrains Mono','Cascadia Mono',Consolas;")
                                 .arg(color(ThemeToken::TextFaint).name()).arg(px(10.5)));
    title->addWidget(row.name);
    title->addWidget(row.model);
    title->addStretch(1);
    row.sub = new QLabel(row.widget);
    row.sub->setObjectName(QStringLiteral("aiModelSub"));
    text->addLayout(title);
    text->addWidget(row.sub);
    lay->addLayout(text, 1);
    row.size = new QLabel(row.widget);
    row.size->setObjectName(QStringLiteral("aiModelSize"));
    row.size->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    row.size->setMinimumWidth(qRound(fh * 4.5));
    row.size->setStyleSheet(QStringLiteral("color:%1;font-family:'JetBrains Mono','Cascadia Mono',Consolas;")
                                .arg(color(ThemeToken::TextMuted).name()));
    lay->addWidget(row.size);
    row.chip = new QLabel(row.widget);
    row.chip->setObjectName(QStringLiteral("aiModelChip"));
    row.chip->setAlignment(Qt::AlignCenter);
    row.chip->setFixedHeight(px(20));
    lay->addWidget(row.chip, 0, Qt::AlignVCenter);
    auto* buttonBox = new QWidget(row.widget);
    buttonBox->setMinimumWidth(fh * 10);
    row.buttons = new QHBoxLayout(buttonBox);
    row.buttons->setContentsMargins(0, 0, 0, 0);
    row.buttons->setSpacing(qRound(fh * 0.4));
    row.buttons->addStretch(1);
    lay->addWidget(buttonBox);
    return row;
}

void AiModelsDialog::refresh() {
    for (int i = 0; i < m_rows.size(); ++i) fillRow(i);
    refreshUsage();
    m_usageText->setStyleSheet(QStringLiteral("color:%1;font-family:'JetBrains Mono','Cascadia Mono',Consolas;")
                                   .arg(color(ThemeToken::TextMuted).name()));
    m_location->setStyleSheet(QStringLiteral("color:%1;font-family:'JetBrains Mono','Cascadia Mono',Consolas;")
                                  .arg(color(ThemeToken::TextFaint).name()));
    const QString root = janus::ai::modelRoot();
    m_location->setText(m_location->fontMetrics().elidedText(
        qtTrId("位置：%1").arg(QDir::toNativeSeparators(root)), Qt::ElideMiddle, fontMetrics().height() * 24));
    m_location->setToolTip(QDir::toNativeSeparators(root));
    const qint64 leftover = janus::ai::leftoverBytes();
    m_clean->setText(qtTrId("清理 %1").arg(megabytes(leftover)));
    m_clean->setVisible(leftover > 0);
    m_clean->setEnabled(m_runningRow < 0);
    m_move->setEnabled(m_runningRow < 0);
}

void AiModelsDialog::fillRow(int index) {
    const Row& row = m_rows.at(index);
    while (row.buttons->count() > 1) delete row.buttons->takeAt(1)->widget();
    const janus::ai::Footprint fp = footprint(index);
    const bool busy = m_runningRow >= 0;
    QString sub = rowPurpose(index);
    ThemeToken subTone = ThemeToken::TextMuted;
    row.size->setText(megabytes(fp.state == AssetState::Missing ? expectedBytes(index) : fp.bytes));

    if (m_runningRow == index) {
        const qint64 done = m_progress->done.load();
        const qint64 total = m_progress->total.load();
        const auto phase = janus::ai::InstallPhase(m_progress->phase.load());
        const bool verifying = phase == janus::ai::InstallPhase::Verifying;
        setChip(row, verifying ? qtTrId("校验中") : qtTrId("下载中"), ThemeToken::AccentCyan);
        sub = total > 0 ? qtTrId("%1 / %2").arg(megabytes(done), megabytes(total)) : qtTrId("正在准备…");
        auto* cancel = rowButton(row, qtTrId("取消"), QString(), QStringLiteral("aiModelCancel%1").arg(index));
        connect(cancel, &QPushButton::clicked, this, [this] { if (m_cancel) m_cancel->store(true); });
    } else if (m_failures.contains(index)) {
        const janus::ai::Result& failed = m_failures.value(index);
        const bool offline = failed.failure == janus::ai::Failure::Offline;
        const bool noSpace = failed.failure == janus::ai::Failure::NoSpace;
        setChip(row, offline ? qtTrId("离线") : noSpace ? qtTrId("空间不足") : qtTrId("失败"),
                offline ? ThemeToken::TextMuted : noSpace ? ThemeToken::Warning : ThemeToken::Danger);
        sub = failed.error;
        subTone = offline ? ThemeToken::TextMuted : noSpace ? ThemeToken::Warning : ThemeToken::Danger;
        auto* retry = rowButton(row, qtTrId("重试"), QStringLiteral("primary"), QStringLiteral("aiModelRetry%1").arg(index));
        retry->setEnabled(!busy);
        connect(retry, &QPushButton::clicked, this, [this, index] { startInstall(index); });
    } else if (fp.state == AssetState::Ready) {
        setChip(row, qtTrId("就绪"), ThemeToken::Success);
        auto* remove = rowButton(row, qtTrId("删除"), QStringLiteral("danger"), QStringLiteral("aiModelRemove%1").arg(index));
        remove->setEnabled(!busy);
        connect(remove, &QPushButton::clicked, this, [this, index] { confirmRemove(index); });
    } else if (fp.state == AssetState::Broken) {
        setChip(row, qtTrId("已损坏"), ThemeToken::Danger);
        sub = qtTrId("文件不完整，用到时会提示重新下载");
        subTone = ThemeToken::Danger;
        auto* retry = rowButton(row, qtTrId("重试"), QStringLiteral("primary"), QStringLiteral("aiModelRetry%1").arg(index));
        retry->setEnabled(!busy);
        connect(retry, &QPushButton::clicked, this, [this, index] { startInstall(index); });
        auto* remove = rowButton(row, qtTrId("删除"), QStringLiteral("danger"), QStringLiteral("aiModelRemove%1").arg(index));
        remove->setEnabled(!busy);
        connect(remove, &QPushButton::clicked, this, [this, index] { confirmRemove(index); });
    } else {
        setChip(row, qtTrId("未安装"), ThemeToken::TextMuted);
        if (index == 0) {
            sub = qtTrId("下载任一模型时一起下载");
        } else if (index == gpuRow()) {
            auto* get = rowButton(row, qtTrId("下载…"), QString(), QStringLiteral("aiModelDownload%1").arg(index));
            get->setEnabled(!busy);
            connect(get, &QPushButton::clicked, this, [this, index] {
                if (acceptGpuRuntimeLicense(this)) startInstall(index);   // 微软条款要用户先同意
            });
        } else {
            sub = qtTrId("未下载 · 用到时才下载");
            auto* get = rowButton(row, qtTrId("下载"), QString(), QStringLiteral("aiModelDownload%1").arg(index));
            get->setEnabled(!busy);
            connect(get, &QPushButton::clicked, this, [this, index] { startInstall(index); });
        }
    }
    row.sub->setText(sub);
    row.sub->setStyleSheet(QStringLiteral("color:%1;").arg(color(subTone).name()));
}

void AiModelsDialog::setChip(const Row& row, const QString& text, ThemeToken tone) {
    styleChip(row.chip, text, tone, m_themeColor, this);
}

QPushButton* AiModelsDialog::rowButton(const Row& row, const QString& text, const QString& kind,
                                       const QString& objectName) {
    auto* button = new QPushButton(text, row.widget);
    button->setObjectName(objectName);
    button->setAutoDefault(false);
    if (kind == QLatin1String("primary")) button->setProperty("janusPrimary", true);
    if (kind == QLatin1String("danger")) button->setProperty("janusDangerBtn", true);
    row.buttons->addWidget(button);
    return button;
}

void AiModelsDialog::refreshUsage() {
    qint64 runtime = 0, models = 0, leftover = janus::ai::leftoverBytes(), full = expectedBytes(0);
    for (const janus::ai::Footprint& rt : {janus::ai::runtimeFootprint(), janus::ai::gpuRuntimeFootprint()})
        (rt.state == AssetState::Ready ? runtime : leftover) += rt.bytes;
    for (const ModelId id : janus::ai::allModels()) {
        const janus::ai::Footprint fp = janus::ai::modelFootprint(id);
        (fp.state == AssetState::Ready ? models : leftover) += fp.bytes;
        full += janus::ai::modelSpec(id).asset.size;
    }
    const qint64 used = runtime + models + leftover;
    const double denom = double(qMax(used, full));
    m_bar->setSegments({{runtime / denom, color(ThemeToken::AccentCyan)},
                        {models / denom, color(ThemeToken::Success)},
                        {leftover / denom, color(ThemeToken::Warning)}},
                       color(ThemeToken::Hairline));
    const QString labels[3] = {qtTrId("运行库 %1").arg(megabytes(runtime)), qtTrId("模型 %1").arg(megabytes(models)),
                               qtTrId("待清理 %1").arg(megabytes(leftover))};
    for (int i = 0; i < 3; ++i) {
        m_legend[i]->setText(QStringLiteral("<span style=\"color:%1\">&#9632;</span> %2")
                                 .arg(m_legend[i]->property("legendColor").value<QColor>().name(), labels[i].toHtmlEscaped()));
        m_legend[i]->setVisible(i < 2 || leftover > 0);
    }
    const QStorageInfo storage(QDir(janus::ai::modelRoot()).exists() ? janus::ai::modelRoot() : QDir::homePath());
    const QString drive = QDir::toNativeSeparators(storage.rootPath()).chopped(storage.rootPath().endsWith(QLatin1Char('/')) ? 1 : 0);
    m_usageText->setText(qtTrId("共 %1 · %2 剩余 %3")
                             .arg(megabytes(used), drive,
                                  QLocale().formattedDataSize(storage.bytesAvailable(), 0, QLocale::DataSizeTraditionalFormat)));
}

void AiModelsDialog::startInstall(int index) {
    if (m_runningRow >= 0) return;
    m_failures.remove(index);
    m_runningRow = index;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    m_progress = std::make_shared<janus::ai::InstallProgress>();
    const auto cancel = m_cancel;
    const auto progress = m_progress;
    if (index == 0) {
        m_watcher.setFuture(QtConcurrent::run([cancel, progress] {
            return janus::ai::installRuntime(cancel.get(), {}, progress.get());
        }));
    } else if (index == gpuRow()) {
        m_watcher.setFuture(QtConcurrent::run([cancel, progress] {
            return janus::ai::installGpuRuntime(cancel.get(), {}, progress.get());
        }));
    } else {
        const ModelId id = janus::ai::allModels().at(index - 1);
        m_watcher.setFuture(QtConcurrent::run([id, cancel, progress] {
            return janus::ai::install(id, cancel.get(), {}, progress.get());
        }));
    }
    m_poll->start();
    refresh();
}

void AiModelsDialog::installFinished() {
    m_poll->stop();
    const janus::ai::Result result = m_watcher.result();
    if (!result.succeeded() && !result.cancelled) m_failures.insert(m_runningRow, result);
    m_runningRow = -1;
    refresh();
}

void AiModelsDialog::confirmRemove(int index) {
    const QString question = index == 0
        ? qtTrId("删除共享运行库？所有 AI 工具都要重新下载它（约 %1）才能用。").arg(megabytes(janus::ai::runtimeSpec().archive.size))
        : index == gpuRow() ? qtTrId("删除显卡加速运行库？AI 工具会改用 CPU。")
        : qtTrId("删除「%1」？用到时会重新提示下载（约 %2）。").arg(rowName(index), megabytes(expectedBytes(index)));
    if (QMessageBox::question(this, qtTrId("删除模型"), question, QMessageBox::Ok | QMessageBox::Cancel,
                              QMessageBox::Cancel) != QMessageBox::Ok)
        return;
    if (index == 0) janus::ai::removeRuntime();
    else if (index == gpuRow()) janus::ai::removeGpuRuntime();
    else janus::ai::removeModel(janus::ai::allModels().at(index - 1));
    m_failures.remove(index);
    refresh();
}

void AiModelsDialog::changeLocation() {
    const QString current = janus::ai::modelRoot();
    const QString picked = QFileDialog::getExistingDirectory(this, qtTrId("选择模型位置"), current);
    if (picked.isEmpty() || QDir(picked) == QDir(current)) return;
    qint64 installed = janus::ai::runtimeFootprint().bytes + janus::ai::gpuRuntimeFootprint().bytes;
    for (const ModelId id : janus::ai::allModels()) installed += janus::ai::modelFootprint(id).bytes;
    if (installed > 0) {
        QMessageBox box(QMessageBox::Question, qtTrId("更改模型位置"),
                        qtTrId("把已下载的 %1 一起移到新位置？").arg(megabytes(installed)),
                        QMessageBox::NoButton, this);
        auto* move = box.addButton(qtTrId("移动"), QMessageBox::AcceptRole);
        box.addButton(qtTrId("不移动"), QMessageBox::DestructiveRole);
        auto* cancel = box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(move);
        box.exec();
        if (box.clickedButton() == cancel) return;
        if (box.clickedButton() == move) {
            QApplication::setOverrideCursor(Qt::WaitCursor);
            setEnabled(false);
            QFutureWatcher<janus::ai::Result> watcher;
            QEventLoop wait;
            connect(&watcher, &QFutureWatcher<janus::ai::Result>::finished, &wait, &QEventLoop::quit);
            watcher.setFuture(QtConcurrent::run([current, picked] { return janus::ai::relocate(current, picked); }));
            wait.exec();   // 跨盘复制可能要几秒:窗口照常重绘
            setEnabled(true);
            QApplication::restoreOverrideCursor();
            const janus::ai::Result moved = watcher.result();
            if (!moved.succeeded()) {
                QMessageBox::warning(this, qtTrId("更改模型位置"), moved.error);
                return;
            }
        }
    }
    const QString root = QDir(picked) == QDir(defaultRoot()) ? QString() : QDir(picked).absolutePath();
    janus::ai::setModelRoot(root);
    if (m_rootChanged) m_rootChanged(root);
    refresh();
}

}  // namespace ai_models
