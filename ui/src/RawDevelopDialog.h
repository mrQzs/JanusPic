#pragma once

#include "janus/core/RawDevelop.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>

#include <atomic>
#include <memory>

class QLabel;
class QSlider;
class QTimer;

namespace janus::uikit {
class CompareSegment;
class EditNote;
class EditPanel;
class EditSegment;
class StageTag;
}

namespace janus::ui {

// 设计稿 B7-T5「RAW 显影」:左侧预览,右侧画质层级(预览 / 全尺寸 / 导出)和显影参数。
// 打开时先用内嵌 JPEG(当前显示的图),同时在后台按解码层参数解半尺寸 RAW;解完后
// 图像层参数(曝光、色温、降噪、锐化…)在它上面即时预览。只有白平衡来源或高光重建档位
// 变了才重新解码。确定后由主窗口按这些参数做全尺寸显影。
class RawDevelopDialog final : public QDialog {
    Q_OBJECT
public:
    RawDevelopDialog(const QString& path, const QImage& embedded, QSize fullSize,
                     const core::RawDevelopParams& params, QWidget* parent = nullptr);
    ~RawDevelopDialog() override;

    core::RawDevelopParams params() const;
    bool decoding() const { return m_decoding; }

private:
    void buildPanel(uikit::EditPanel* panel);
    void setParams(const core::RawDevelopParams& p);
    void paramsChanged();
    void startDecode();
    void decodeFinished();
    void renderPreview();
    void refreshTiers();

    QString m_path;
    QImage m_embedded;
    QSize m_fullSize;
    QImage m_decoded;                     // 半尺寸解码(再缩到预览大小)
    core::RawDevelopParams m_decodedFor;  // m_decoded 是按哪组解码层参数解的
    bool m_decoding = false;
    bool m_decodeAgain = false;
    std::shared_ptr<std::atomic_bool> m_cancel;
    std::shared_ptr<std::atomic_int> m_progress;
    struct Decoded { QImage preview; QSize full; };
    QFutureWatcher<Decoded> m_watcher;
    QLabel* m_fullSub = nullptr;
    QTimer* m_poll = nullptr;
    QTimer* m_debounce = nullptr;

    QLabel* m_preview = nullptr;
    uikit::CompareSegment* m_compare = nullptr;
    uikit::StageTag* m_tag = nullptr;
    QLabel* m_tierState[3] = {};
    QWidget* m_tierRow[3] = {};
    QSlider* m_exposure = nullptr;
    QLabel* m_exposureValue = nullptr;
    uikit::EditSegment* m_wb = nullptr;
    QWidget* m_temperatureRow = nullptr;
    QWidget* m_tintRow = nullptr;
    QSlider* m_temperature = nullptr;
    QLabel* m_temperatureValue = nullptr;
    QSlider* m_tint = nullptr;
    QLabel* m_tintValue = nullptr;
    QSlider* m_highlight = nullptr;
    QLabel* m_highlightValue = nullptr;
    QSlider* m_denoise = nullptr;
    QLabel* m_denoiseValue = nullptr;
    QSlider* m_sharpen = nullptr;
    QLabel* m_sharpenValue = nullptr;
    uikit::EditNote* m_note = nullptr;
};

}  // namespace janus::ui
