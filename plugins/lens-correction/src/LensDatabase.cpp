#include "LensDatabase.h"

#include <QDirIterator>
#include <QFile>
#include <QXmlStreamReader>

#include <algorithm>
#include <cmath>
#include <mutex>

namespace lens {

namespace {

QString normalized(const QString& text) {
    QString out;
    out.reserve(text.size());
    for (const QChar c : text)
        if (c.isLetterOrNumber()) out += c.toLower();
    return out;
}

bool anyEquals(const QStringList& values, const QString& wanted) {
    return std::any_of(values.cbegin(), values.cend(),
                       [&](const QString& v) { return normalized(v) == wanted; });
}

double number(const QXmlStreamAttributes& attrs, const char* name, double fallback) {
    const QStringView v = attrs.value(QLatin1String(name));
    bool ok = false;
    const double d = v.toDouble(&ok);
    return ok ? d : fallback;
}

double aspectOf(const QString& text) {
    const int colon = text.indexOf(QLatin1Char(':'));
    if (colon > 0) {
        const double a = text.left(colon).toDouble(), b = text.mid(colon + 1).toDouble();
        return a > 0 && b > 0 ? std::max(a, b) / std::min(a, b) : 1.5;
    }
    const double v = text.toDouble();
    return v >= 1.0 ? v : 1.5;
}

void readCalibration(QXmlStreamReader& xml, Lens& lens) {
    while (xml.readNextStartElement()) {
        const QXmlStreamAttributes a = xml.attributes();
        const QStringView model = a.value(QLatin1String("model"));
        if (xml.name() == QLatin1String("distortion")) {
            DistortionCalib c;
            c.focal = number(a, "focal", 0);
            if (model == QLatin1String("poly3")) {
                c.model = DistortionModel::Poly3;
                c.terms[0] = number(a, "k1", 0);
            } else if (model == QLatin1String("poly5")) {
                c.model = DistortionModel::Poly5;
                c.terms[0] = number(a, "k1", 0);
                c.terms[1] = number(a, "k2", 0);
            } else if (model == QLatin1String("ptlens")) {
                c.model = DistortionModel::PTLens;
                c.terms[0] = number(a, "a", 0);
                c.terms[1] = number(a, "b", 0);
                c.terms[2] = number(a, "c", 0);
            }
            if (c.model != DistortionModel::None) lens.distortion.push_back(c);
        } else if (xml.name() == QLatin1String("tca")) {
            TcaCalib c;
            c.focal = number(a, "focal", 0);
            if (model == QLatin1String("linear")) {
                c.model = TcaModel::Linear;
                c.terms[0] = number(a, "kr", 1);
                c.terms[1] = number(a, "kb", 1);
            } else if (model == QLatin1String("poly3")) {
                c.model = TcaModel::Poly3;
                c.terms[0] = number(a, "vr", 1);
                c.terms[1] = number(a, "vb", 1);
                c.terms[2] = number(a, "cr", 0);
                c.terms[3] = number(a, "cb", 0);
                c.terms[4] = number(a, "br", 0);
                c.terms[5] = number(a, "bb", 0);
            }
            if (c.model != TcaModel::None) lens.tca.push_back(c);
        } else if (xml.name() == QLatin1String("vignetting") && model == QLatin1String("pa")) {
            VignettingCalib c;
            c.focal = number(a, "focal", 0);
            c.aperture = number(a, "aperture", 0);
            c.distance = number(a, "distance", 1000);
            c.terms[0] = number(a, "k1", 0);
            c.terms[1] = number(a, "k2", 0);
            c.terms[2] = number(a, "k3", 0);
            if (c.focal > 0 && c.aperture > 0 && c.distance > 0) lens.vignetting.push_back(c);
        }
        xml.skipCurrentElement();
    }
}

std::unique_ptr<Lens> readLens(QXmlStreamReader& xml) {
    auto lens = std::make_unique<Lens>();
    while (xml.readNextStartElement()) {
        const QStringView name = xml.name();
        if (name == QLatin1String("maker")) {
            const bool primary = xml.attributes().value(QLatin1String("lang")).isEmpty();
            const QString text = xml.readElementText().trimmed();
            if (primary && lens->maker.isEmpty()) lens->maker = text;
        } else if (name == QLatin1String("model")) {
            const bool primary = xml.attributes().value(QLatin1String("lang")).isEmpty();
            const QString text = xml.readElementText().trimmed();
            if (primary && lens->model.isEmpty()) lens->model = text;
            lens->models << text;
        } else if (name == QLatin1String("mount")) {
            lens->mounts << xml.readElementText().trimmed();
        } else if (name == QLatin1String("cropfactor")) {
            lens->crop = xml.readElementText().toDouble();
        } else if (name == QLatin1String("aspect-ratio")) {
            lens->aspect = aspectOf(xml.readElementText().trimmed());
        } else if (name == QLatin1String("focal")) {
            const QXmlStreamAttributes a = xml.attributes();
            lens->minFocal = number(a, "min", number(a, "value", 0));
            lens->maxFocal = number(a, "max", lens->minFocal);
            xml.skipCurrentElement();
        } else if (name == QLatin1String("calibration")) {
            readCalibration(xml, *lens);
        } else {
            xml.skipCurrentElement();
        }
    }
    if (lens->minFocal <= 0) {   // 没写焦距范围:按标定点推
        for (const auto& d : lens->distortion) {
            lens->minFocal = lens->minFocal > 0 ? std::min(lens->minFocal, d.focal) : d.focal;
            lens->maxFocal = std::max(lens->maxFocal, d.focal);
        }
        for (const auto& v : lens->vignetting) {
            lens->minFocal = lens->minFocal > 0 ? std::min(lens->minFocal, v.focal) : v.focal;
            lens->maxFocal = std::max(lens->maxFocal, v.focal);
        }
    }
    if (lens->crop <= 0) lens->crop = 1.0;
    return lens;
}

std::unique_ptr<Camera> readCamera(QXmlStreamReader& xml) {
    auto camera = std::make_unique<Camera>();
    QString english;
    while (xml.readNextStartElement()) {
        const QStringView name = xml.name();
        if (name == QLatin1String("maker")) {
            camera->makers << xml.readElementText().trimmed();
        } else if (name == QLatin1String("model")) {
            const bool en = xml.attributes().value(QLatin1String("lang")) == QLatin1String("en");
            const QString text = xml.readElementText().trimmed();
            if (en) english = text;
            camera->models << text;
        }
        else if (name == QLatin1String("mount")) camera->mount = xml.readElementText().trimmed();
        else if (name == QLatin1String("cropfactor")) camera->crop = xml.readElementText().toDouble();
        else xml.skipCurrentElement();
    }
    if (camera->crop <= 0) camera->crop = 1.0;
    const QString model = english.isEmpty() ? camera->models.value(0) : english;
    const QString maker = camera->makers.value(camera->makers.size() - 1);   // 最后一个通常是英文短名
    camera->displayName = maker.isEmpty() || model.startsWith(maker, Qt::CaseInsensitive)
        ? model : maker + QLatin1Char(' ') + model;
    return camera;
}

template <typename Calib>
void bracket(const QVector<Calib>& calibs, double focal, const Calib*& lower, const Calib*& upper) {
    lower = upper = nullptr;
    for (const Calib& c : calibs) {
        if (c.model != calibs.front().model) continue;   // 和 lensfun 一样只认第一种模型
        if (c.focal <= focal && (!lower || c.focal > lower->focal)) lower = &c;
        if (c.focal >= focal && (!upper || c.focal < upper->focal)) upper = &c;
    }
}

template <typename Calib, size_t N>
void interpolateTerms(const Calib* lower, const Calib* upper, double focal, double (&out)[N]) {
    const Calib* only = !lower ? upper : !upper ? lower : nullptr;
    if (only || lower->focal == upper->focal) {
        const Calib* c = only ? only : lower;
        std::copy(std::begin(c->terms), std::end(c->terms), out);
        return;
    }
    const double t = (focal - lower->focal) / (upper->focal - lower->focal);
    for (size_t i = 0; i < N; ++i) out[i] = lower->terms[i] + t * (upper->terms[i] - lower->terms[i]);
}

}  // namespace

QStringList fuzzyWords(const QString& text) {
    QStringList words;
    int i = 0;
    const int n = int(text.size());
    while (i < n) {
        while (i < n && text.at(i).isSpace()) ++i;
        if (i >= n) break;
        const int start = i++;
        int strip = 0;
        const QChar first = text.at(start);
        if (first.isDigit()) {
            while (i < n && (text.at(i).isDigit() || text.at(i) == QLatin1Char('.'))) ++i;
            if (i - start >= 2 && text.at(i - 2) == QLatin1Char('.') && text.at(i - 1) == QLatin1Char('0')) strip = 2;
        } else if (first.isPunct() || first.isSymbol()) {
            while (i < n && (text.at(i).isPunct() || text.at(i).isSymbol())) ++i;
        } else {
            while (i < n && !text.at(i).isSpace() && !text.at(i).isDigit() && !text.at(i).isPunct()
                   && !text.at(i).isSymbol())
                ++i;
        }
        // 单个标点、单个 f 不算词;「+」「*」在镜头名里有意义,保留。
        if (i - start == 1 && (first.isPunct() || first.isSymbol() || first.toLower() == QLatin1Char('f'))
            && first != QLatin1Char('*') && first != QLatin1Char('+'))
            continue;
        words << text.mid(start, i - start - strip).toCaseFolded();
    }
    std::sort(words.begin(), words.end());
    return words;
}

int fuzzyScore(const QStringList& pattern, const QStringList& match) {
    if (pattern.isEmpty() || match.isEmpty()) return 0;
    QStringList pool = match;
    int hits = 0;
    for (const QString& word : pattern) {
        const int at = int(pool.indexOf(word));
        if (at < 0) return 0;
        pool.removeAt(at);
        ++hits;
    }
    return hits * 200 / int(pattern.size() + match.size());
}

const Database& Database::builtin() {
    static Database db;
    static std::once_flag once;
    std::call_once(once, [] {
        QDirIterator it(QStringLiteral(":/lensfun"), {QStringLiteral("*.xml")}, QDir::Files);
        while (it.hasNext()) {
            QFile file(it.next());
            if (file.open(QIODevice::ReadOnly)) db.load(file.readAll());
        }
    });
    return db;
}

bool Database::load(const QByteArray& data) {
    QXmlStreamReader xml(data);
    if (!xml.readNextStartElement() || xml.name() != QLatin1String("lensdatabase")) return false;
    while (xml.readNextStartElement()) {
        const QStringView name = xml.name();
        if (name == QLatin1String("lens")) {
            auto lens = readLens(xml);
            if (!lens->model.isEmpty()) m_lenses.push_back(std::move(lens));
        } else if (name == QLatin1String("camera")) {
            auto camera = readCamera(xml);
            if (!camera->models.isEmpty()) m_cameras.push_back(std::move(camera));
        } else if (name == QLatin1String("mount")) {
            QString mount;
            QStringList compat;
            while (xml.readNextStartElement()) {
                if (xml.name() == QLatin1String("name")) mount = xml.readElementText().trimmed();
                else if (xml.name() == QLatin1String("compat")) compat << xml.readElementText().trimmed();
                else xml.skipCurrentElement();
            }
            if (!mount.isEmpty()) m_mountCompat[mount] << compat;
        } else {
            xml.skipCurrentElement();
        }
    }
    return !xml.hasError();
}

const Camera* Database::findCamera(const QString& make, const QString& model) const {
    const QString wantMake = normalized(make), wantModel = normalized(model);
    if (wantModel.isEmpty()) return nullptr;
    const Camera* modelOnly = nullptr;
    for (const auto& camera : m_cameras) {
        if (!anyEquals(camera->models, wantModel)) continue;
        if (anyEquals(camera->makers, wantMake)) return camera.get();
        if (!modelOnly) modelOnly = camera.get();
    }
    return modelOnly;
}

bool Database::compatible(const Lens& lens, const Camera& camera) const {
    if (lens.crop > camera.crop * 1.04) return false;   // 标定画幅比机身小,参数套不上
    const QStringList compat = m_mountCompat.value(camera.mount);
    return std::any_of(lens.mounts.cbegin(), lens.mounts.cend(), [&](const QString& m) {
        return m == camera.mount || compat.contains(m);
    });
}

QVector<Database::Match> Database::findLenses(const Camera* camera, const QString& exifLens, double focal) const {
    QVector<Match> matches;
    const QStringList pattern = fuzzyWords(exifLens);
    if (pattern.isEmpty()) return matches;
    for (const auto& lens : m_lenses) {
        if (camera && !compatible(*lens, *camera)) continue;
        if (focal > 0 && lens->minFocal > 0
            && (focal < lens->minFocal * 0.96 || focal > lens->maxFocal * 1.04))
            continue;
        int best = 0;
        for (const QString& model : lens->models) best = std::max(best, fuzzyScore(pattern, fuzzyWords(model)));
        if (best > 0) matches.push_back({lens.get(), best});
    }
    std::stable_sort(matches.begin(), matches.end(), [](const Match& a, const Match& b) { return a.score > b.score; });
    return matches;
}

const Lens* Database::lens(const QString& maker, const QString& model) const {
    for (const auto& lens : m_lenses)
        if (lens->model == model && (maker.isEmpty() || lens->maker == maker)) return lens.get();
    return nullptr;
}

QVector<const Lens*> Database::lensesFor(const Camera* camera) const {
    QVector<const Lens*> out;
    for (const auto& lens : m_lenses)
        if (!camera || compatible(*lens, *camera)) out.push_back(lens.get());
    std::sort(out.begin(), out.end(), [](const Lens* a, const Lens* b) {
        return a->maker != b->maker ? a->maker < b->maker : a->model < b->model;
    });
    return out;
}

Profile interpolate(const Lens& lens, double crop, double focal, double aperture, double distance) {
    Profile p;
    p.calibCrop = lens.crop;
    p.calibAspect = lens.aspect;
    if (crop <= 0 || crop / lens.crop < 0.96 || focal <= 0) return p;

    const DistortionCalib *dLow = nullptr, *dHigh = nullptr;
    if (!lens.distortion.isEmpty()) {
        bracket(lens.distortion, focal, dLow, dHigh);
        if (dLow || dHigh) {
            p.distortionModel = lens.distortion.front().model;
            interpolateTerms(dLow, dHigh, focal, p.distortion);
        }
    }
    const TcaCalib *tLow = nullptr, *tHigh = nullptr;
    if (!lens.tca.isEmpty()) {
        bracket(lens.tca, focal, tLow, tHigh);
        if (tLow || tHigh) {
            p.tcaModel = lens.tca.front().model;
            interpolateTerms(tLow, tHigh, focal, p.tca);
        }
    }
    if (!lens.vignetting.isEmpty() && aperture > 0) {
        // lensfun 的距离度量:焦距按镜头焦段归一,光圈和对焦距离取倒数。
        const double range = lens.maxFocal - lens.minFocal;
        const auto dist = [&](const VignettingCalib& c) {
            double f1 = focal - lens.minFocal, f2 = c.focal - lens.minFocal;
            if (range > 0) { f1 /= range; f2 /= range; }
            const double a1 = 4.0 / aperture, a2 = 4.0 / c.aperture;
            const double d1 = 0.1 / std::max(distance, 0.01), d2 = 0.1 / c.distance;
            return std::sqrt((f2 - f1) * (f2 - f1) + (a2 - a1) * (a2 - a1) + (d2 - d1) * (d2 - d1));
        };
        double total = 0, nearest = 1e9, terms[3] = {0, 0, 0};
        const VignettingCalib* exact = nullptr;
        for (const VignettingCalib& c : lens.vignetting) {
            const double d = dist(c);
            if (d < 0.0001) { exact = &c; break; }
            nearest = std::min(nearest, d);
            const double w = 1.0 / std::pow(d, 3.5);
            for (int i = 0; i < 3; ++i) terms[i] += w * c.terms[i];
            total += w;
        }
        if (exact) {
            std::copy(std::begin(exact->terms), std::end(exact->terms), p.vignetting);
            p.hasVignetting = true;
        } else if (total > 0 && nearest <= 1.0) {
            for (int i = 0; i < 3; ++i) p.vignetting[i] = terms[i] / total;
            p.hasVignetting = true;
        }
    }
    return p;
}

}  // namespace lens
