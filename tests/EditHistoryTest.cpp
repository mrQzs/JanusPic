// B7-T4 逐步缓存:改第 k 步时从能命中的最长前缀接着算;换图清空;超预算淘汰最久没用的。
#include "EditHistory.h"

#include <QtTest>

#include <atomic>

using namespace janus;

namespace {

class AddRed final : public uikit::IEditOperation {
public:
    mutable std::atomic_int calls{0};
    QString id() const override { return QStringLiteral("test.addRed"); }
    int version() const override { return 1; }
    QString title() const override { return QStringLiteral("加红"); }
    QString summarize(const QVariantMap&) const override { return {}; }
    QVariantMap upgrade(const QVariantMap& p, int) const override { return p; }
    QImage apply(const QImage& input, const QVariantMap& p, const std::atomic_bool*) const override {
        ++calls;
        QImage out = input.convertToFormat(QImage::Format_ARGB32);
        const int amount = p.value(QStringLiteral("amount")).toInt();
        for (int y = 0; y < out.height(); ++y)
            for (int x = 0; x < out.width(); ++x) {
                const QRgb c = out.pixel(x, y);
                out.setPixel(x, y, qRgb(qMin(255, qRed(c) + amount), qGreen(c), qBlue(c)));
            }
        return out;
    }
    void edit(const QImage&, const QVariantMap&, QWidget*, std::function<void(const QVariantMap&)>) const override {}
};

core::EditStep step(int amount) {
    core::EditStep s;
    s.opId = QStringLiteral("test.addRed");
    s.params = {{QStringLiteral("amount"), amount}};
    return s;
}

}  // namespace

class EditHistoryTest final : public QObject {
    Q_OBJECT
private slots:
    void cachedPrefixSkipsUnchangedSteps() {
        ui::EditHistory history{QString()};   // 不落盘
        AddRed op;
        QVERIFY(history.registerOperation(&op));
        history.documentOpened(QStringLiteral("C:/x/a.png"), 0, 1, false);
        QImage original(8, 8, QImage::Format_ARGB32);
        original.fill(Qt::blue);
        const QVector<core::EditStep> steps{step(10), step(20)};

        QVector<QImage> outputs;
        const QImage result = history.renderContext().run(steps, 0, original, nullptr, nullptr, &outputs);
        QCOMPARE(outputs.size(), 2);
        QCOMPARE(qRed(result.pixel(0, 0)), 30);
        history.storeOutputs(steps, 0, outputs);

        auto start = history.cachedStart(steps, original);
        QCOMPARE(start.from, 2);                                  // 整条都命中
        QCOMPARE(qRed(start.input.pixel(0, 0)), 30);

        QVector<core::EditStep> changedLast = steps;
        changedLast[1].params = {{QStringLiteral("amount"), 50}};   // 改第 2 步:从第 1 步的输出接着算
        start = history.cachedStart(changedLast, original);
        QCOMPARE(start.from, 1);
        QCOMPARE(qRed(start.input.pixel(0, 0)), 10);
        op.calls = 0;
        const QImage again = history.renderContext().run(changedLast, start.from, start.input, nullptr);
        QCOMPARE(op.calls.load(), 1);                            // 只算了一步
        QCOMPARE(qRed(again.pixel(0, 0)), 60);

        QVector<core::EditStep> changedFirst = steps;
        changedFirst[0].enabled = false;                         // 改第 1 步:前缀全失效
        QCOMPARE(history.cachedStart(changedFirst, original).from, 0);

        history.setCacheBudget(1);                               // 超预算:淘汰
        QCOMPARE(history.cachedStart(steps, original).from, 0);

        history.storeOutputs(steps, 0, outputs);
        history.setCacheBudget(256LL * 1024 * 1024);
        history.documentOpened(QStringLiteral("C:/x/b.png"), 0, 2, false);   // 换图清空
        QCOMPARE(history.cachedStart(steps, original).from, 0);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(EditHistory, EditHistoryTest)
#include "EditHistoryTest.moc"
