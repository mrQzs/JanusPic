#pragma once

#include "BrandDialog.h"

#include <QFileInfo>
#include <QImage>
#include <QStringList>

class QButtonGroup;
class QFrame;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace janus::base { class IConfigStore; }

namespace janus::ui {

// ── 文件名校验(主窗口与文件浏览窗共用)────────────────────────────────────────
// 只做不碰磁盘的检查:空名、Windows 非法字符(含控制字符)、「.」「..」、结尾点、
// 保留设备名(CON / PRN / AUX / NUL / COM1-9 / LPT1-9,带任意扩展名同病)。
// 返回给用户看的原因;合法返回空串。
QString fileNameProblem(const QString& name);
// 同目录已有同名项(文件或文件夹)。仅大小写不同按同一文件放行,除非目录开了大小写
// 敏感、另有一个只差大小写的项并存。会列目录:只在确认时调用,别在每次按键时调用。
bool renameTargetTaken(const QFileInfo& source, const QString& newName);

// 重命名(设计稿 B2-11):只改主干,扩展名淡色固定在后面(改扩展名不会转换格式,
// 看图窗里多半是误操作)。输入时即时校验字符与保留名;按「重命名」才查同名。
class RenameDialog final : public BrandDialog {
    Q_OBJECT
public:
    RenameDialog(const QString& path, janus::plugin::ThemeMode mode, QWidget* parent = nullptr);

    QString newFileName() const;     // 主干 + 原扩展名;主干末尾重复输入的本扩展名会去掉
    QLineEdit* stemEdit() const { return m_stem; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void refresh();                  // 即时校验 + 输入框随文字伸缩
    void tryAccept();
    void showProblem(const QString& text);
    void styleField(bool focused);

    QFileInfo    m_source;
    QFrame*      m_field = nullptr;
    QLineEdit*   m_stem = nullptr;
    QLabel*      m_suffix = nullptr;
    QLabel*      m_problem = nullptr;
    QPushButton* m_accept = nullptr;
};

// ── 复制 / 移动到文件夹 ─────────────────────────────────────────────────────────
// 最近目标(ui/file/recentTargetDirs,最多 5 个,旧版单值 lastCopyTargetDir 并入),
// 去掉来源文件夹与已不存在的本地文件夹,再补「桌面」「图片」。
QStringList recentTransferTargets(janus::base::IConfigStore* cfg, const QString& sourceDir);
void rememberTransferTarget(janus::base::IConfigStore* cfg, const QString& dir);

class TransferDialog final : public BrandDialog {
    Q_OBJECT
public:
    struct Spec {
        QStringList names;            // 文件名(标题句)
        QString     sourceDir;
        bool        move = false;     // 初始分段
        bool        allowMove = true; // 压缩包内是临时副本,不能移动
        QStringList targets;          // recentTransferTargets()
    };
    TransferDialog(const Spec& spec, janus::plugin::ThemeMode mode, QWidget* parent = nullptr);

    bool isMove() const;
    QString targetDir() const;        // 选中的目标(绝对路径)
    QListWidget* targetList() const { return m_list; }
    void selectTarget(const QString& dir);   // 置顶并选中(浏览… 选回的文件夹)

private:
    void syncOperation();
    void refresh();
    void browse();
    void tryAccept();

    Spec          m_spec;
    QButtonGroup* m_ops = nullptr;
    QListWidget*  m_list = nullptr;
    QLabel*       m_problem = nullptr;
    QPushButton*  m_accept = nullptr;
};

// ── 同名冲突 ────────────────────────────────────────────────────────────────────
// 两张卡片对照「目标文件夹中已有」与「正在复制 / 移动 / 保存」:缩略图、尺寸、大小、
// 修改时间。缩略图与尺寸在后台读(大 HEIC / RAW 不卡对话框),先显示占位。
// 按钮:覆盖 / 全部覆盖 / 取消 / 全部保留两者 / 保留两者(默认);「全部」只在
// 后面还有冲突时出现。Esc / 关闭 = 取消。
class ConflictDialog final : public BrandDialog {
    Q_OBJECT
public:
    enum class Choice { Cancel, Overwrite, KeepBoth };
    struct Card {
        QString tag;        // 目标文件夹中已有 / 正在复制 …
        QString path;       // 盘上文件;为空时用 image
        QImage  image;      // 内存里的图(快速另存的编辑结果)
        QString name;       // 为空取 path 的文件名
    };
    struct Spec {
        QString folder;     // 目标文件夹(标题句取其名)
        Card    existing;
        Card    incoming;
        QString progress;   // 批量:正在复制 12 个文件,这是第 1 个冲突(共 3 个)。
        int     remaining = 0;   // 之后还有几个冲突;>0 才给「全部」两键
    };
    ConflictDialog(const Spec& spec, janus::plugin::ThemeMode mode, QWidget* parent = nullptr);

    Choice choice() const { return m_choice; }
    bool applyToAll() const { return m_all; }

private:
    QFrame* buildCard(const Card& card, const QString& objectName);
    void finish(Choice choice, bool all);

    Choice m_choice = Choice::Cancel;
    bool   m_all = false;
};

// 批量冲突的进度句(浏览窗多选复制 / 移动)。
QString conflictProgressText(bool move, int files, int index, int total);

}  // namespace janus::ui
