#pragma once

#include "PdfBuilder.h"

#include <QDialog>
#include <QHash>
#include <QImage>
#include <QList>
#include <QPixmap>
#include <QStringList>
#include <QThreadPool>
#include <QVector>
#include <QWidget>

class QButtonGroup;
class QFutureWatcherBase;
class QLabel;
class QListWidget;
class QPushButton;
class QSlider;

namespace janus::uikit {
class EditFooter;
class EditSection;
class EditSegment;
class StagePill;
class ToolListPane;
}

namespace janus::imagetopdf {

// B9-06 页面预览:按 pageGeometry(与导出同一函数)画当前页的纸、虚线页边距与图;
// 读不出的图画「无法读取」。图按目标尺寸 / DPR 缩一次存起来。无 Q_OBJECT。
class PdfPagePreview final : public QWidget {
public:
    explicit PdfPagePreview(QWidget* parent = nullptr);
    void setPage(const QImage& image, const QSize& imagePx, const PageSpec& spec,
                 const QString& caption, bool unreadable);
    QRectF pageRectForTest() const { return m_pageRect; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QImage   m_image;
    QSize    m_imagePx;
    PageSpec m_spec;
    QString  m_caption;
    bool     m_unreadable = false;
    QPixmap  m_scaled;
    QSize    m_scaledFor;
    QRectF   m_pageRect;
};

// B9-06 图片转 PDF(T3 工具:左页清单 · 中页面预览 · 右纸张与版式 · 底栏)。清单可拖拽 /
// 增删 / 重排,导出时按清单顺序组装 PageSpec 调 buildPdf。缩略图与预览图后台异步解码
// (QtConcurrent + QImageReader,与 buildPdf 同一解码器:预览读不出的,导出也会跳过)。
class ImageToPdfDialog final : public QDialog {
    Q_OBJECT
public:
    explicit ImageToPdfDialog(const QStringList& paths,
                              QWidget* parent = nullptr);
    ~ImageToPdfDialog() override;

    // 测试直连入口。
    Q_INVOKABLE int  pageCount() const;                    // 清单当前页数
    Q_INVOKABLE void setPages(const QStringList& paths);   // 替换清单
    Q_INVOKABLE bool exportTo(const QString& pdfPath);     // 读控件→PageSpec→PDF

    QStringList orderedPaths() const;   // 按清单当前顺序的路径
    PageSpec    currentSpec() const;    // 从控件读出的页面设置

private:
    struct Probe {               // 后台读出的缩略 / 原尺寸 / 能否读取
        QImage thumb;
        QSize  size;
        bool   readable = false;
    };

    QWidget* buildParamsPane();

    void addPaths(const QStringList& paths);   // 去重追加
    void moveCurrent(int delta);               // 上/下移当前项
    void removeCurrent();                       // 删除当前项
    void onAddClicked();                        // 文件对话框加图
    void onExportClicked();                     // 保存对话框 + 导出
    void reloadThumbnails();                    // 补齐未缓存缩略图
    void requestPreview();                      // 当前页的预览图(异步,按路径缓存)
    void refreshPreview();
    void refreshParams();
    void updateSummary();

    janus::uikit::ToolListPane* m_pane = nullptr;
    QListWidget* m_list = nullptr;
    PdfPagePreview* m_preview = nullptr;
    janus::uikit::StagePill* m_pager = nullptr;
    QButtonGroup* m_paperGroup = nullptr;
    janus::uikit::EditSection* m_paperSection = nullptr;
    janus::uikit::EditSegment* m_orientation = nullptr;
    janus::uikit::EditSegment* m_fit = nullptr;
    QSlider*     m_margin = nullptr;
    QLabel*      m_marginValue = nullptr;
    QList<QWidget*> m_layoutRows;   // 贴合图片时停用的三行
    janus::uikit::EditFooter* m_footer = nullptr;
    QPushButton* m_exportBtn = nullptr;
    QLabel*      m_summary = nullptr;

    // 缩略图异步解码：每批一个独立 watcher（结果自带 path，回填不依赖可变
    // 批次快照，避免复用同一 watcher 时旧信号按新批次索引错位）。
    QThreadPool m_thumbPool;
    QList<QFutureWatcherBase*> m_thumbWatchers;
    QHash<QString, Probe> m_probes;            // 已读出的缩略 / 尺寸,按路径缓存
    QHash<QString, QImage> m_previewCache;     // 预览图(长边 ≤ 1400),最多留几张
    QStringList m_previewOrder;
    QString m_previewPending;
};

}  // namespace janus::imagetopdf
