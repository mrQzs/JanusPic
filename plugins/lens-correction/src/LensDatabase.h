#pragma once

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>

// B7-T6 镜头校正:lensfun 镜头库(CC BY-SA 3.0)的读取、匹配与插值。只用它的数据,
// 模型公式按 lensfun 文档自己实现(不引入依赖 GLib 的 lensfun 库)。
namespace lens {

enum class DistortionModel { None, Poly3, Poly5, PTLens };
enum class TcaModel { None, Linear, Poly3 };

struct DistortionCalib {
    double focal = 0;
    DistortionModel model = DistortionModel::None;
    double terms[3] = {0, 0, 0};   // poly3: k1;poly5: k1 k2;ptlens: a b c
};
struct TcaCalib {
    double focal = 0;
    TcaModel model = TcaModel::None;
    double terms[6] = {1, 1, 0, 0, 0, 0};   // vr vb cr cb br bb(linear 只用 vr=kr、vb=kb)
};
struct VignettingCalib {
    double focal = 0, aperture = 0, distance = 0;
    double terms[3] = {0, 0, 0};   // pa:k1 k2 k3
};

struct Lens {
    QString maker;
    QString model;          // 库里的主型号(英文),也是编辑记录里的键
    QStringList models;     // 各语言写法,匹配时都试
    QStringList mounts;
    double crop = 1.0;      // 标定用的机身裁切系数
    double aspect = 1.5;    // 标定画幅长宽比
    double minFocal = 0, maxFocal = 0;
    QVector<DistortionCalib> distortion;
    QVector<TcaCalib> tca;
    QVector<VignettingCalib> vignetting;
};

struct Camera {
    QStringList makers;
    QStringList models;
    QString displayName;   // 给人看的写法(优先英文型号,如「Canon EOS R6 Mark II」而不是 EXIF 的「R6m2」)
    QString mount;
    double crop = 1.0;
};

// 某个焦距 / 光圈 / 对焦距离下插值出来的校正参数。
struct Profile {
    DistortionModel distortionModel = DistortionModel::None;
    double distortion[3] = {0, 0, 0};
    TcaModel tcaModel = TcaModel::None;
    double tca[6] = {1, 1, 0, 0, 0, 0};
    bool hasVignetting = false;
    double vignetting[3] = {0, 0, 0};
    double calibCrop = 1.0;
    double calibAspect = 1.5;

    bool hasDistortion() const { return distortionModel != DistortionModel::None; }
    bool hasTca() const { return tcaModel != TcaModel::None; }
};

class Database {
public:
    // 内置库(插件资源里的 XML),第一次调用时解析,之后共用;线程安全。
    static const Database& builtin();

    bool load(const QByteArray& xml);   // 追加一份 XML(测试与内置库共用)

    const Camera* findCamera(const QString& make, const QString& model) const;
    struct Match {
        const Lens* lens = nullptr;
        int score = 0;   // 0..100,lensfun 的模糊匹配分
    };
    // EXIF 镜头名的每个词都要出现在库里的型号中(lensfun 默认的严格匹配);按分数从高到低。
    QVector<Match> findLenses(const Camera* camera, const QString& exifLens, double focal) const;
    const Lens* lens(const QString& maker, const QString& model) const;
    // 手动选择用:与机身卡口兼容、裁切系数够用的镜头;camera 为空时全部。
    QVector<const Lens*> lensesFor(const Camera* camera) const;
    int lensCount() const { return int(m_lenses.size()); }

private:
    bool compatible(const Lens& lens, const Camera& camera) const;

    std::vector<std::unique_ptr<Lens>> m_lenses;
    std::vector<std::unique_ptr<Camera>> m_cameras;
    QHash<QString, QStringList> m_mountCompat;   // 卡口 → 可转接的卡口
};

// lensfun 的分词:按字符类切(数字段含小数点、标点段、字母段),丢掉单个标点和单个 f,
// 数字去掉末尾的 .0,统一小写。
QStringList fuzzyWords(const QString& text);
// pattern 的每个词都在 match 里才算数;分数 = 2 × 命中 / (两边词数之和) × 100。
int fuzzyScore(const QStringList& pattern, const QStringList& match);

// 插值:畸变 / 色差取相邻两个焦距线性插值;暗角按焦距 / 光圈 / 对焦距离做反距离加权(p = 3.5)。
// 图片的裁切系数比标定的小超过 4%(标定画幅更小)时没有参数。
Profile interpolate(const Lens& lens, double crop, double focal, double aperture, double distance);

}  // namespace lens
