#pragma once

#include "CollageEngine.h"

#include <QColor>
#include <QDialog>
#include <QFutureWatcher>
#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>
#include <QThreadPool>

#include <atomic>
#include <memory>

class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTimer;
class QCloseEvent;

namespace janus::core { class IImageSourceRegistry; }

namespace janus::collage {

// 片I2(F10/P27) 拼接预览控件:把合成图整幅贴合本控件居中显示(浮点缩放,极端比例不消失)。
// 只读绘制;无 Q_OBJECT(仅重写 paintEvent)。
class CollagePreview final : public QWidget {
public:
    explicit CollagePreview(QWidget* parent = nullptr);
    void setImage(const QImage& composite);
    QSize sizeHint() const override;
    // 保比贴合 area 的目标矩形(浮点缩放 + 维度钳 ≥1 + 居中);img/area 空 → 空矩形。静态供单测。
    static QRect fittedTarget(const QSize& img, const QRect& area);

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QImage m_img;
};

// 片I2 图片拼接对话框:左预览合成图,右侧可重排/删除的图片清单 + 布局(横/竖/网格)、间距、
// 网格列数、底色、格式;导出单张合成图(复用 core QuickSaver)。
class CollageDialog final : public QDialog {
    Q_OBJECT
public:
    // sources:解码用(支持全部格式);paths:参与拼接的图(超上限截断);baseName:导出默认主名。
    CollageDialog(janus::core::IImageSourceRegistry* sources, const QStringList& paths,
                  const QString& baseName, QWidget* parent = nullptr);
    ~CollageDialog() override;

    // 测试观察(Q_INVOKABLE:E2E 经 meta-object 跨 DLL 边界调用)。
    Q_INVOKABLE int   imageCount() const { return int(m_images.size()); }
    Q_INVOKABLE QSize compositeSizeForTest() const { return m_composite.size(); }

    // 测试/导出核心:把当前合成图写入 filePath(绕过 QFileDialog)。jpg 后缀先合成白底(去 alpha)。
    // 合成图为空或路径空 → 空串;成功返回实际写入路径。
    Q_INVOKABLE QString exportTo(const QString& filePath);

    // 规范化导出路径:无后缀时补上所选格式后缀(否则 saveTo 无从判格式而失败);
    // 已有显式后缀则保留(尊重用户明确输入)。静态,供单测。
    static QString withSuffix(const QString& path, const QString& suffix);

    static constexpr int kMaxImages = 16;   // 拼接张数上限(超则截断,info 提示)

private:
    struct DecodeResult {
        QVector<QImage> images;
        QStringList names;
        bool truncated = false;
    };
    struct ComposeResult {
        quint64 generation = 0;
        QImage image;
    };

    void beginDecode(janus::core::IImageSourceRegistry* sources,
                     const QStringList& paths);
    void rebuild();          // 据控件重算合成 → 刷新预览与提示
    void startCompose();
    void applyComposite(const QImage& image);
    void refreshList();      // 由 m_names 重建清单(保留选中位)
    void moveCurrent(int delta);
    void removeCurrent();
    void onPickBackground();
    void onExport();
    CollageOptions optionsFromControls() const;
    QString currentSuffix() const;

protected:
    void closeEvent(QCloseEvent* event) override;

private:

    QVector<QImage> m_images;
    QStringList     m_names;
    QString         m_baseName;
    QColor          m_background = Qt::white;
    bool            m_truncated  = false;
    bool            m_loading = true;
    bool            m_composeRunning = false;
    bool            m_composePending = false;
    bool            m_closeWhenIdle = false;
    quint64         m_composeGeneration = 0;
    QImage          m_composite;

    CollagePreview* m_preview = nullptr;
    QListWidget*    m_list    = nullptr;
    QComboBox*      m_layout  = nullptr;
    QSpinBox*       m_spacing = nullptr;
    QSpinBox*       m_columns = nullptr;
    QLabel*         m_columnsLabel = nullptr;
    QPushButton*    m_bgBtn   = nullptr;
    QComboBox*      m_format  = nullptr;
    QLabel*         m_info    = nullptr;
    QPushButton*    m_export  = nullptr;
    QPushButton*    m_upBtn   = nullptr;
    QPushButton*    m_downBtn = nullptr;
    QPushButton*    m_removeBtn = nullptr;
    QTimer*         m_rebuildTimer = nullptr;
    QThreadPool     m_workerPool;
    QFutureWatcher<DecodeResult>* m_decodeWatcher = nullptr;
    QFutureWatcher<ComposeResult>* m_composeWatcher = nullptr;
    std::shared_ptr<std::atomic_bool> m_cancelFlag;
};

}  // namespace janus::collage
