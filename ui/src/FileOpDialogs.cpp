#include "FileOpDialogs.h"

#include "janus/base/ConfigStore.h"
#include "janus/core/SystemThumbnailer.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/uikit/IconRepository.h"

#include <QButtonGroup>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFrame>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

namespace janus::ui {
using namespace janus::uikit;

using janus::uikit::ChromeToken;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

namespace {

const QString kMonoFamilies = QStringLiteral(
    "\"JetBrains Mono\", \"SF Mono\", \"Menlo\", \"Cascadia Mono\", \"Consolas\", \"PingFang SC\", \"Microsoft YaHei UI\", monospace");

QString cleanDir(const QString& dir) {
    return QDir::cleanPath(QDir::fromNativeSeparators(dir));
}

bool samePath(const QString& a, const QString& b) {
    return !a.isEmpty() && !b.isEmpty()
        && QString::compare(cleanDir(a), cleanDir(b), Qt::CaseInsensitive) == 0;
}

void styleProblem(QLabel* label, const QColor& ink) {
    label->setWordWrap(true);
    label->setStyleSheet(QStringLiteral("background: transparent; color: %1;").arg(ink.name()));
    label->hide();
}

}  // namespace

// ── 文件名校验 ─────────────────────────────────────────────────────────────────

QString fileNameProblem(const QString& name) {
    if (name.trimmed().isEmpty()) return qtTrId("文件名不能为空。");
    static const QRegularExpression badChars(QStringLiteral("[\\x00-\\x1f\\\\/:*?\"<>|]"));
    if (badChars.match(name).hasMatch())
        return qtTrId("文件名不能包含以下字符：\\ / : * ? \" < > |");
    // 结尾点会被系统静默剥离(名不符);「.」「..」同属此类。
    if (name.endsWith(QLatin1Char('.'))) return qtTrId("文件名不能以点结尾。");
    static const QRegularExpression reserved(
        QStringLiteral("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(\\.|$)"),
        QRegularExpression::CaseInsensitiveOption);
    if (const auto match = reserved.match(name); match.hasMatch())
        return qtTrId("「%1」是 Windows 保留设备名，不能用作文件名。").arg(match.captured(1));
    return {};
}

bool renameTargetTaken(const QFileInfo& source, const QString& newName) {
    const bool caseOnly = QString::compare(newName, source.fileName(), Qt::CaseInsensitive) == 0;
    if (!caseOnly) return QFileInfo::exists(source.absoluteDir().absoluteFilePath(newName));
    // 目录开了大小写敏感(WSL 场景)时,只差大小写的两个文件可并存:按目录实名判定。
    // (canonicalFilePath 在 Windows 上保留查询串的大小写,分不清自身与并存文件。)
    const QStringList names = QDir(source.absolutePath())
        .entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    for (const QString& existing : names)
        if (existing != source.fileName()
            && QString::compare(existing, newName, Qt::CaseInsensitive) == 0)
            return true;
    return false;
}

// ── 重命名 ─────────────────────────────────────────────────────────────────────

namespace {
BrandDialog::Frame renameFrame(const QFileInfo& source) {
    BrandDialog::Frame frame;
    frame.title = qtTrId("重命名");
    frame.heading = qtTrId("重命名「%1」").arg(shortFileName(source.fileName()));
    frame.iconId = QStringLiteral("rename");
    frame.part = QStringLiteral("rename");
    return frame;
}
}  // namespace

RenameDialog::RenameDialog(const QString& path, ThemeMode mode, QWidget* parent)
    : BrandDialog(renameFrame(QFileInfo(path)), mode, parent), m_source(path) {
    setObjectName(QStringLiteral("renameDialog"));
    // 输入框 = 外框里的主干编辑 + 淡色扩展名;主干编辑随文字伸缩,扩展名紧跟其后。
    m_field = new QFrame(this);
    m_field->setObjectName(QStringLiteral("renameField"));
    m_field->setFixedHeight(34);
    m_field->setCursor(Qt::IBeamCursor);
    auto* row = new QHBoxLayout(m_field);
    row->setContentsMargins(10, 0, 10, 0);
    row->setSpacing(0);
    m_stem = new QLineEdit(m_field);
    m_stem->setObjectName(QStringLiteral("renameStem"));
    m_stem->setFrame(false);
    m_stem->setAccessibleName(qtTrId("新文件名"));
    m_stem->setAccessibleDescription(qtTrId("扩展名保持不变"));
    m_stem->setStyleSheet(
        QStringLiteral("QLineEdit { border: none; background: transparent; padding: 0;"
                       " color: %1; font-family: %2; font-size: %3px;"
                       " selection-background-color: %4; selection-color: %1; }")
            .arg(color(ThemeToken::Text).name(), kMonoFamilies)
            .arg(px(13))
            .arg(color(ThemeToken::AccentCyanSoft).name(QColor::HexArgb)));
    m_stem->setText(m_source.suffix().isEmpty() ? m_source.fileName()
                                                : m_source.completeBaseName());
    m_stem->selectAll();
    row->addWidget(m_stem);
    m_suffix = new QLabel(m_field);
    m_suffix->setObjectName(QStringLiteral("renameSuffix"));
    m_suffix->setStyleSheet(QStringLiteral("background: transparent; color: %1; font-family: %2;"
                                           " font-size: %3px;")
                                .arg(color(ThemeToken::TextFaint).name(), kMonoFamilies)
                                .arg(px(13)));
    if (!m_source.suffix().isEmpty())
        m_suffix->setText(QLatin1Char('.') + m_source.suffix());
    else
        m_suffix->hide();
    row->addWidget(m_suffix);
    row->addStretch(1);
    content()->addWidget(m_field);
    m_field->installEventFilter(this);
    m_stem->installEventFilter(this);

    m_problem = new QLabel(this);
    m_problem->setObjectName(QStringLiteral("renameProblem"));
    styleProblem(m_problem, color(ThemeToken::Danger));
    content()->addWidget(m_problem);

    addButtonStretch();
    auto* cancel = addButton(qtTrId("取消"), ButtonKind::Secondary,
                             QStringLiteral("renameCancel"));
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    m_accept = addButton(qtTrId("重命名"), ButtonKind::Primary, QStringLiteral("renameAccept"));
    connect(m_accept, &QPushButton::clicked, this, &RenameDialog::tryAccept);

    connect(m_stem, &QLineEdit::textChanged, this, &RenameDialog::refresh);
    styleField(false);
    m_stem->ensurePolished();     // 先套上等宽字体,首次量宽才准
    m_suffix->ensurePolished();
    refresh();
    m_stem->setFocus();
}

QString RenameDialog::newFileName() const {
    QString stem = m_stem->text().trimmed();
    const QString suffix = m_source.suffix();
    if (suffix.isEmpty()) return stem;
    // 习惯全选后连扩展名一起输入(photo.png):本扩展名不再重复追加。其它扩展名照原样
    // 作为主干的一部分(扩展名不在这里改)。
    const QString dotted = QLatin1Char('.') + suffix;
    if (stem.size() > dotted.size() && stem.endsWith(dotted, Qt::CaseInsensitive))
        stem.chop(dotted.size());
    return stem + dotted;
}

void RenameDialog::refresh() {
    const bool empty = m_stem->text().trimmed().isEmpty();
    showProblem(empty ? QString() : fileNameProblem(newFileName()));
    m_accept->setEnabled(!empty && m_problem->isHidden());

    // 主干编辑宽度 = 文字宽 + 光标余量,封顶时 QLineEdit 自己横向滚动。
    const QFontMetrics fm(m_stem->font());
    const int column = width() - 2 - 48 - 40 - 16;   // 内容列:外缘、左右边距、图块、间距
    const int room = column - 2 - 20 - m_suffix->fontMetrics().horizontalAdvance(m_suffix->text());
    m_stem->setFixedWidth(std::clamp(fm.horizontalAdvance(m_stem->text()) + 8, 24,
                                     std::max(24, room)));
}

void RenameDialog::tryAccept() {
    refresh();
    if (!m_accept->isEnabled()) return;
    const QString name = newFileName();
    if (name == m_source.fileName()) {   // 未改:调用方静默返回
        accept();
        return;
    }
    if (renameTargetTaken(m_source, name)) {
        showProblem(qtTrId("「%1」已存在，不会覆盖，请换一个名字。").arg(shortFileName(name)));
        m_accept->setEnabled(false);     // 再输入即重新校验
        m_stem->setFocus();
        return;
    }
    accept();
}

void RenameDialog::showProblem(const QString& text) {
    m_problem->setText(text);
    m_problem->setVisible(!text.isEmpty());
    m_stem->setAccessibleDescription(text.isEmpty() ? qtTrId("扩展名保持不变") : text);
}

void RenameDialog::styleField(bool focused) {
    const QColor edge = focused ? janus::uikit::chromeColor(ChromeToken::AccentRing, mode())
                                : color(ThemeToken::HairlineStrong);
    m_field->setStyleSheet(QStringLiteral("QFrame#renameField { background: %1;"
                                          " border: 1px solid %2; border-radius: 6px; }")
                               .arg(color(ThemeToken::SurfaceRaised).name(),
                                    edge.name(QColor::HexArgb)));
}

bool RenameDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_field && event->type() == QEvent::MouseButtonPress) {
        m_stem->setFocus(Qt::MouseFocusReason);   // 点外框空白处 = 点输入框末尾
        m_stem->end(false);
        return true;
    }
    if (watched == m_stem
        && (event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut))
        styleField(event->type() == QEvent::FocusIn);
    return BrandDialog::eventFilter(watched, event);
}

// ── 复制 / 移动到文件夹 ─────────────────────────────────────────────────────────

namespace {

constexpr int kRecentTargets = 5;
constexpr int kTargetRow = 34;

QString recentKey() { return QStringLiteral("ui/file/recentTargetDirs"); }
QString lastKey() { return QStringLiteral("ui/file/lastCopyTargetDir"); }

QStringList storedTargets(janus::base::IConfigStore* cfg) {
    if (!cfg) return {};
    QStringList stored = cfg->get(recentKey(), QStringList{}).toStringList();
    // 旧版只记一个「上次目标」;浏览窗的文件夹选择仍写它,比列表更新时放到最前。
    const QString last = cfg->get(lastKey(), QString{}).toString();
    if (!last.isEmpty()
        && std::none_of(stored.begin(), stored.end(),
                        [&last](const QString& dir) { return samePath(dir, last); }))
        stored.prepend(last);
    return stored;
}

QString standardDir(QStandardPaths::StandardLocation location) {
    return cleanDir(QStandardPaths::writableLocation(location));
}

QString targetLabel(const QString& dir) {
    if (samePath(dir, standardDir(QStandardPaths::DesktopLocation))) return qtTrId("桌面");
    if (samePath(dir, standardDir(QStandardPaths::PicturesLocation))) return qtTrId("图片");
    return QDir::toNativeSeparators(dir);
}

QString headingFor(const QStringList& names, bool move) {
    if (names.size() > 1)
        return move ? qtTrId("把选中的 %1 个文件移动到…").arg(names.size())
                    : qtTrId("把选中的 %1 个文件复制到…").arg(names.size());
    const QString name = shortFileName(names.value(0));
    return move ? qtTrId("把「%1」移动到…").arg(name) : qtTrId("把「%1」复制到…").arg(name);
}

BrandDialog::Frame transferFrame(const TransferDialog::Spec& spec) {
    BrandDialog::Frame frame;
    frame.title = spec.move ? qtTrId("移动到文件夹") : qtTrId("复制到文件夹");
    frame.heading = headingFor(spec.names, spec.move);
    frame.iconId = QStringLiteral("copy");
    frame.width = 580;
    frame.part = QStringLiteral("transfer");
    return frame;
}

}  // namespace

QStringList recentTransferTargets(janus::base::IConfigStore* cfg, const QString& sourceDir) {
    QStringList out;
    const auto add = [&out, &sourceDir](const QString& raw, bool mustExist) {
        const QString dir = cleanDir(raw);
        if (dir.isEmpty() || dir == QLatin1String(".") || samePath(dir, sourceDir)) return;
        if (std::any_of(out.begin(), out.end(),
                        [&dir](const QString& known) { return samePath(known, dir); }))
            return;
        // 已删除的本地文件夹不再列出;网络路径不在打开对话框时探测(离线共享会卡住),
        // 确认时再查。
        if (mustExist && !dir.startsWith(QLatin1String("//")) && !QFileInfo(dir).isDir()) return;
        out.append(dir);
    };
    const QStringList stored = storedTargets(cfg);
    for (const QString& dir : stored.mid(0, kRecentTargets)) add(dir, true);
    add(standardDir(QStandardPaths::DesktopLocation), true);
    add(standardDir(QStandardPaths::PicturesLocation), true);
    return out;
}

void rememberTransferTarget(janus::base::IConfigStore* cfg, const QString& dir) {
    if (!cfg || dir.isEmpty()) return;
    const QString clean = cleanDir(dir);
    QStringList stored = storedTargets(cfg);
    stored.erase(std::remove_if(stored.begin(), stored.end(),
                                [&clean](const QString& known) { return samePath(known, clean); }),
                 stored.end());
    stored.prepend(clean);
    cfg->set(recentKey(), stored.mid(0, kRecentTargets));
    cfg->set(lastKey(), clean);   // 浏览窗的文件夹选择从这里起步
}

TransferDialog::TransferDialog(const Spec& spec, ThemeMode mode, QWidget* parent)
    : BrandDialog(transferFrame(spec), mode, parent), m_spec(spec) {
    setObjectName(QStringLiteral("transferDialog"));
    // 复制 / 移动分段:同一个对话框切换,标题、标题句、主按钮跟着变。
    auto* ops = new QWidget(this);
    ops->setObjectName(QStringLiteral("transferOps"));
    ops->setAccessibleName(qtTrId("复制或移动"));
    // 带选择器:不带的声明会连带作用到子按钮,盖掉全局分段样式。
    ops->setStyleSheet(QStringLiteral("QWidget#transferOps { background: transparent; }"));
    auto* opsRow = new QHBoxLayout(ops);
    opsRow->setContentsMargins(0, 0, 0, 0);
    opsRow->setSpacing(0);
    m_ops = new QButtonGroup(this);
    m_ops->setExclusive(true);
    const struct { const char* id; const char* text; const char* pos; } segments[] = {
        {"transferCopy", "复制", "first"}, {"transferMove", "移动", "last"}};
    for (int i = 0; i < 2; ++i) {
        auto* segment = new QPushButton(qtTrId(segments[i].text), ops);
        segment->setObjectName(QLatin1String(segments[i].id));
        segment->setCheckable(true);
        segment->setAutoDefault(false);
        segment->setProperty("janusSegment", true);
        segment->setProperty("janusSegmentPos", QLatin1String(segments[i].pos));
        segment->setMinimumWidth(64);
        m_ops->addButton(segment, i);
        opsRow->addWidget(segment);
    }
    const bool move = spec.move && spec.allowMove;
    m_ops->button(move ? 1 : 0)->setChecked(true);
    if (!spec.allowMove) {
        m_ops->button(1)->setEnabled(false);
        m_ops->button(1)->setToolTip(qtTrId("压缩包里的图片是临时副本，不能移动"));
    }
    content()->addWidget(ops, 0, Qt::AlignLeft);

    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("transferTargets"));
    m_list->setAccessibleName(qtTrId("目标文件夹"));
    m_list->setTextElideMode(Qt::ElideMiddle);
    m_list->setUniformItemSizes(true);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setIconSize(QSize(16, 16));
    m_list->setStyleSheet(
        QStringLiteral(
            "QListWidget#transferTargets { background: %1; border: 1px solid %2;"
            " border-radius: 8px; padding: 4px; outline: none; font-family: %3;"
            " font-size: %4px; }"
            "QListWidget#transferTargets::item { height: %5px; border-radius: 6px;"
            " padding: 0 4px; color: %6; }"
            "QListWidget#transferTargets::item:hover { background: %7; }"
            "QListWidget#transferTargets::item:selected { background: %8; color: %6; }")
            .arg(color(ThemeToken::Surface).name(), color(ThemeToken::Hairline).name(),
                 kMonoFamilies)
            .arg(px(12))
            .arg(kTargetRow)
            .arg(color(ThemeToken::Text).name(), color(ThemeToken::SurfaceHover).name(),
                 color(ThemeToken::AccentCyanSoft).name(QColor::HexArgb)));
    for (const QString& dir : spec.targets) selectTarget(dir);
    content()->addWidget(m_list);

    m_problem = new QLabel(this);
    m_problem->setObjectName(QStringLiteral("transferProblem"));
    styleProblem(m_problem, color(ThemeToken::Danger));
    content()->addWidget(m_problem);

    auto* browseBtn = addButton(qtTrId("浏览…"), ButtonKind::Secondary,
                                QStringLiteral("transferBrowse"));
    connect(browseBtn, &QPushButton::clicked, this, &TransferDialog::browse);
    addButtonStretch();
    auto* cancel = addButton(qtTrId("取消"), ButtonKind::Secondary,
                             QStringLiteral("transferCancel"));
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    m_accept = addButton(QString(), ButtonKind::Primary, QStringLiteral("transferAccept"));
    connect(m_accept, &QPushButton::clicked, this, &TransferDialog::tryAccept);

    connect(m_ops, &QButtonGroup::idToggled, this, [this](int, bool on) {
        if (on) syncOperation();
    });
    connect(m_list, &QListWidget::currentRowChanged, this, &TransferDialog::refresh);
    // 双击 = 确认。不接 itemActivated:列表里按 Enter 会同时冒泡到默认按钮,确认两次。
    connect(m_list, &QListWidget::itemDoubleClicked, this, &TransferDialog::tryAccept);
    m_list->setCurrentRow(0);   // 最近一次的目标在最前
    syncOperation();
    refresh();
    m_list->setFocus();
}

bool TransferDialog::isMove() const { return m_ops->checkedId() == 1; }

QString TransferDialog::targetDir() const {
    const QListWidgetItem* item = m_list->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString();
}

void TransferDialog::selectTarget(const QString& raw) {
    const QString dir = cleanDir(raw);
    if (dir.isEmpty()) return;
    for (int row = 0; row < m_list->count(); ++row)
        if (samePath(m_list->item(row)->data(Qt::UserRole).toString(), dir)) {
            m_list->setCurrentRow(row);
            return;
        }
    // 构造时按顺序追加;之后(浏览… 选回的)置顶。
    const bool building = !m_accept;
    auto* item = new QListWidgetItem(
        IconRepository::icon(QStringLiteral("folder"), color(ThemeToken::TextMuted), 16),
        targetLabel(dir));
    item->setData(Qt::UserRole, dir);
    item->setToolTip(QDir::toNativeSeparators(dir));
    item->setData(Qt::AccessibleTextRole, QDir::toNativeSeparators(dir));
    item->setSizeHint(QSize(0, kTargetRow));
    if (building) {
        m_list->addItem(item);
    } else {
        m_list->insertItem(0, item);
        m_list->setCurrentRow(0);
    }
    const int rows = std::clamp(m_list->count(), 1, 7);
    m_list->setFixedHeight(rows * kTargetRow + 2 * 4 + 2);   // 行 + 上下内边距 + 边框
    m_list->setVisible(m_list->count() > 0);
}

void TransferDialog::syncOperation() {
    const bool move = isMove();
    setTitle(move ? qtTrId("移动到文件夹") : qtTrId("复制到文件夹"));
    setHeading(headingFor(m_spec.names, move));
    m_accept->setText(move ? qtTrId("移动") : qtTrId("复制"));
}

void TransferDialog::refresh() {
    const QString dir = targetDir();
    const QString problem = samePath(dir, m_spec.sourceDir)
        ? qtTrId("目标就是当前图片所在的文件夹。") : QString();
    m_problem->setText(problem);
    m_problem->setVisible(!problem.isEmpty());
    m_accept->setEnabled(!dir.isEmpty() && problem.isEmpty());
}

void TransferDialog::browse() {
    const QString start = targetDir().isEmpty() ? m_spec.sourceDir : targetDir();
    const QString picked = QFileDialog::getExistingDirectory(this, windowTitle(), start);
    if (!picked.isEmpty()) selectTarget(picked);
    refresh();
}

void TransferDialog::tryAccept() {
    refresh();
    if (!m_accept->isEnabled()) return;
    const QString dir = targetDir();
    if (!QFileInfo(dir).isDir()) {
        // 列表里的网络路径没预先探测,或文件夹在对话框打开期间被删。
        delete m_list->takeItem(m_list->currentRow());
        refresh();
        m_problem->setText(qtTrId("目标文件夹不存在：%1").arg(QDir::toNativeSeparators(dir)));
        m_problem->show();
        return;
    }
    accept();
}

// ── 同名冲突 ────────────────────────────────────────────────────────────────────

namespace {

constexpr QSize kThumb(56, 42);
constexpr int kProbeEdge = 168;   // 3× 缩略框长边,够高 DPR 屏下采样

struct Probe {
    QSize  size;    // 显示朝向下的像素尺寸;读不出为无效
    QImage thumb;
};

// 后台线程里跑:只读文件头取尺寸,按目标尺寸解码(JPEG 走 DCT 缩放);Qt 读不了的
// 格式(HEIC / RAW …)取 Windows Shell 缩略图。
Probe probeImage(const QString& path, const QImage& image) {
    Probe out;
    if (!image.isNull()) {
        out.size = image.size();
        out.thumb = image.scaled(kProbeEdge, kProbeEdge, Qt::KeepAspectRatio,
                                 Qt::SmoothTransformation);
        return out;
    }
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize stored = reader.size();
    if (stored.isValid()) {
        out.size = (reader.transformation() & QImageIOHandler::TransformationRotate90)
            ? stored.transposed() : stored;
        reader.setScaledSize(stored.scaled(kProbeEdge, kProbeEdge, Qt::KeepAspectRatio));
        out.thumb = reader.read();
    }
    if (out.thumb.isNull()) out.thumb = janus::core::SystemThumbnailer::load(path, kProbeEdge);
    return out;
}

QString fileSize(const QFileInfo& info) {
    return info.exists()
        ? QLocale().formattedDataSize(info.size(), 1, QLocale::DataSizeTraditionalFormat)
        : QString();
}

QString fileTime(const QFileInfo& info) {
    return info.exists() ? QLocale().toString(info.lastModified(), QStringLiteral("yyyy-MM-dd HH:mm"))
                         : QString();
}

QString folderName(const QString& folder) {
    const QString name = QDir(folder).dirName();
    return name.isEmpty() || name == QLatin1String(".") ? QDir::toNativeSeparators(folder) : name;
}

BrandDialog::Frame conflictFrame(const ConflictDialog::Spec& spec) {
    BrandDialog::Frame frame;
    frame.title = qtTrId("同名冲突");
    frame.heading = qtTrId("「%1」中已有同名文件").arg(folderName(spec.folder));
    frame.body = spec.progress;
    frame.iconId = QStringLiteral("alert");
    frame.tone = BrandDialog::Tone::Warning;
    frame.width = 680;
    frame.part = QStringLiteral("conflict");
    return frame;
}

}  // namespace

QString conflictProgressText(bool move, int files, int index, int total) {
    return move ? qtTrId("正在移动 %1 个文件，这是第 %2 个冲突（共 %3 个）。")
                      .arg(files).arg(index).arg(total)
                : qtTrId("正在复制 %1 个文件，这是第 %2 个冲突（共 %3 个）。")
                      .arg(files).arg(index).arg(total);
}

ConflictDialog::ConflictDialog(const Spec& spec, ThemeMode mode, QWidget* parent)
    : BrandDialog(conflictFrame(spec), mode, parent) {
    setObjectName(QStringLiteral("conflictDialog"));
    auto* cards = new QHBoxLayout;
    cards->setSpacing(10);
    cards->addWidget(buildCard(spec.existing, QStringLiteral("conflictExisting")), 1);
    cards->addWidget(buildCard(spec.incoming, QStringLiteral("conflictIncoming")), 1);
    content()->addLayout(cards);

    const bool more = spec.remaining > 0;
    auto* overwrite = addButton(qtTrId("覆盖"), ButtonKind::Danger,
                                QStringLiteral("conflictOverwrite"));
    connect(overwrite, &QPushButton::clicked, this, [this] { finish(Choice::Overwrite, false); });
    if (more) {
        auto* all = addButton(qtTrId("全部覆盖"), ButtonKind::Danger,
                              QStringLiteral("conflictOverwriteAll"));
        all->setToolTip(qtTrId("其余 %1 个冲突也覆盖").arg(spec.remaining));
        connect(all, &QPushButton::clicked, this, [this] { finish(Choice::Overwrite, true); });
    }
    addButtonStretch();
    auto* cancel = addButton(qtTrId("取消"), ButtonKind::Secondary,
                             QStringLiteral("conflictCancel"));
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    if (more) {
        auto* all = addButton(qtTrId("全部保留两者"), ButtonKind::Secondary,
                              QStringLiteral("conflictKeepAll"));
        all->setToolTip(qtTrId("其余 %1 个冲突也保留两者").arg(spec.remaining));
        connect(all, &QPushButton::clicked, this, [this] { finish(Choice::KeepBoth, true); });
    }
    auto* keep = addButton(qtTrId("保留两者"), ButtonKind::Primary,
                           QStringLiteral("conflictKeepBoth"));
    keep->setToolTip(qtTrId("新文件自动编号，原文件不动"));
    connect(keep, &QPushButton::clicked, this, [this] { finish(Choice::KeepBoth, false); });
}

QFrame* ConflictDialog::buildCard(const Card& card, const QString& objectName) {
    auto* frame = new QFrame(this);
    frame->setObjectName(objectName);
    frame->setStyleSheet(QStringLiteral("QFrame#%1 { background: %2; border: 1px solid %3;"
                                        " border-radius: 8px; }"
                                        "QFrame#%1 QLabel { background: transparent; }")
                             .arg(objectName, color(ThemeToken::SurfaceSunken).name(),
                                  color(ThemeToken::Hairline).name()));
    auto* row = new QHBoxLayout(frame);
    row->setContentsMargins(10, 10, 10, 10);
    row->setSpacing(10);
    auto* thumb = new QLabel(frame);
    thumb->setObjectName(objectName + QStringLiteral("Thumb"));
    thumb->setFixedSize(kThumb);
    thumb->setAlignment(Qt::AlignCenter);
    thumb->setPixmap(IconRepository::pixmap(QStringLiteral("image"),
                                            color(ThemeToken::TextFaint), 18));
    row->addWidget(thumb, 0, Qt::AlignTop);

    auto* text = new QVBoxLayout;
    text->setSpacing(2);
    const auto line = [&](const QString& value, const QColor& ink, bool mono,
                          const QString& name) {
        auto* label = new QLabel(value, frame);
        label->setObjectName(name);
        label->setStyleSheet(QStringLiteral("color: %1; font-size: %2px;%3")
                                 .arg(ink.name())
                                 .arg(px(11))
                                 .arg(mono ? QStringLiteral(" font-family: %1;").arg(kMonoFamilies)
                                           : QString()));
        label->ensurePolished();   // 省略宽度按样式表字号量
        text->addWidget(label);
        return label;
    };
    line(card.tag, color(ThemeToken::TextFaint), false, objectName + QStringLiteral("Tag"));
    const QString name = card.name.isEmpty() ? QFileInfo(card.path).fileName() : card.name;
    auto* nameLabel = line(name, color(ThemeToken::Text), true, objectName + QStringLiteral("Name"));
    // 卡片宽固定(对话框定宽 680):按可用宽度中段省略,全名放提示。
    const int nameWidth = (680 - 2 - 48 - 40 - 16 - 10) / 2 - 2 - 20 - kThumb.width() - 10;
    const QString elided = nameLabel->fontMetrics().elidedText(name, Qt::ElideMiddle, nameWidth);
    nameLabel->setText(elided);
    if (elided != name) nameLabel->setToolTip(name);
    // 尺寸 · 大小 一行,修改时间单独一行(卡片窄,挤在一行会被截断)。
    const QFileInfo info(card.path);
    const QString facts = card.path.isEmpty() ? QString() : fileSize(info);
    auto* meta = line(facts, color(ThemeToken::TextMuted), true, objectName + QStringLiteral("Meta"));
    if (!card.path.isEmpty())
        line(fileTime(info), color(ThemeToken::TextMuted), true, objectName + QStringLiteral("Time"));
    text->addStretch(1);
    row->addLayout(text, 1);
    frame->setAccessibleName(QStringLiteral("%1 %2").arg(card.tag, name));

    // 缩略图与尺寸在后台读;对话框先关了就丢弃结果(watcher 随对话框销毁)。
    auto* watcher = new QFutureWatcher<Probe>(this);
    connect(watcher, &QFutureWatcher<Probe>::finished, this, [this, watcher, thumb, meta, facts] {
        const Probe probe = watcher->result();
        watcher->deleteLater();
        if (!probe.thumb.isNull()) {
            const qreal dpr = devicePixelRatioF();
            QImage fitted = probe.thumb.scaled(kThumb * dpr, Qt::KeepAspectRatio,
                                               Qt::SmoothTransformation);
            fitted.setDevicePixelRatio(dpr);
            thumb->setPixmap(QPixmap::fromImage(fitted));
        }
        if (probe.size.isValid()) {
            const QString dims = QStringLiteral("%1×%2").arg(probe.size.width())
                                     .arg(probe.size.height());
            meta->setText(facts.isEmpty() ? dims : dims + QStringLiteral(" · ") + facts);
        }
    });
    watcher->setFuture(QtConcurrent::run(probeImage, card.path, card.image));
    return frame;
}

void ConflictDialog::finish(Choice choice, bool all) {
    m_choice = choice;
    m_all = all;
    accept();
}

}  // namespace janus::ui
