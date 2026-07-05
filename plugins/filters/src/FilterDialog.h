#pragma once

#include <QDialog>
#include <QImage>
#include <QSet>
#include <QString>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSlider;

// P19 滤镜库对话框：左侧滤镜列表（含小预览），右侧大预览 + 强度滑杆，
// 支持导入自定义 .cube。accept 后由调用方取 selectedCube()/strength() 应用。
class FilterDialog final : public QDialog {
    Q_OBJECT
public:
    // presetNames + 一个把 (cubeText, strength) 套到预览缩略图的回调由插件注入，
    // 避免对话框依赖 Lut3D / 插件内部类型。
    using CubeForPreset = std::function<QString(const QString&)>;
    using ApplyFn = std::function<QImage(const QImage& src, const QString& cube, double)>;

    FilterDialog(const QImage& source, const QStringList& presets,
                 CubeForPreset cubeForPreset, ApplyFn applyFn, QWidget* parent = nullptr);

    QString selectedCube() const { return m_selectedCube; }
    double  strength() const;
    int     grain() const;       // 0..100 颗粒
    int     vignette() const;    // 0..100 暗角

    // P19 收藏(插件注入 ConfigStore 读写;对话框内星标切换即时保存)。
    using FavoritesSaver = std::function<void(const QStringList&)>;
    void setFavorites(const QStringList& names, FavoritesSaver saver);

    // 片5 B3 铺开:「应用并另存为…」按下并 accept 后为真,插件据此
    // publish save-as.requested(裁剪/调色同范式)。
    bool saveAsRequested() const { return m_saveAsRequested; }

private:
    void rebuildList();
    void updatePreview();
    void schedulePreview();   // 片10b:200ms 防抖(超时顺带记撤销快照)
    void resetAll();   // 片5:选中回「原图」,强度 100/颗粒 0/暗角 0
    // 片10b:状态快照撤销/重做(选中滤镜名+强度+颗粒+暗角)。
    QString snapshotState() const;
    void restoreState(const QString& snap);
    void pushUndoSnapshot();
    void undo();
    void redo();

    QImage        m_source;
    QImage        m_previewBase;
    QStringList   m_presets;
    CubeForPreset m_cubeForPreset;
    ApplyFn       m_apply;
    QString       m_selectedCube;   // 当前选中滤镜的 cube 文本（自定义导入也存这）
    QListWidget*  m_list = nullptr;
    QSlider*      m_strength = nullptr;
    QLabel*       m_preview = nullptr;

    // P19 滤镜库扩容
    QLineEdit*    m_search = nullptr;
    QVector<QPushButton*> m_catSeg;
    QString       m_category;      // 当前分类("全部")
    QPushButton*  m_favOnly = nullptr;
    QSet<QString> m_favorites;
    FavoritesSaver m_saveFavorites;
    QSlider*      m_grain = nullptr;
    QSlider*      m_vignette = nullptr;
    QVector<QPair<QString, QString>> m_imported;   // 导入 .cube(名, 文本)
    bool          m_saveAsRequested = false;       // 片5:B3 另存意图

    // 片10b:三态对比(0 原图/1 对比/2 结果)、防抖与撤销栈。
    int m_viewMode = 2;
    QVector<QPushButton*> m_viewSeg;
    class QTimer* m_debounce = nullptr;
    QVector<QString> m_undoStack;   // "滤镜名\x1f强度\x1f颗粒\x1f暗角"
    int m_undoIndex = -1;
};
