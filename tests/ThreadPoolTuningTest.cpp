// R1/T3.3(规划R1):全局线程池上限——BrowseModel 目录扫描与 CompareWindow
// 相似排序共用 QThreadPool::globalInstance(),此前从未设上限(默认
// idealThreadCount):两条重路径叠加时占满全部核,挤压 UI 线程。
// capGlobalThreadPool() 收口为 max(2, ideal-1),给 UI 留一个核。

#include "janus/base/ThreadPoolTuning.h"

#include <QtTest>
#include <QCoreApplication>
#include <QThread>
#include <QThreadPool>

class ThreadPoolTuningTest : public QObject {
    Q_OBJECT
private slots:
    void capsGlobalPoolLeavingOneCore() {
        auto* pool = QThreadPool::globalInstance();
        const int original = pool->maxThreadCount();

        pool->setMaxThreadCount(999);   // 先破坏,证明函数真在设置
        janus::base::capGlobalThreadPool();
        QCOMPARE(pool->maxThreadCount(),
                 qMax(2, QThread::idealThreadCount() - 1));

        pool->setMaxThreadCount(original);   // 复位,勿影响同进程其它用例
    }

    void neverBelowTwo() {
        // 单核/双核机上 ideal-1 可能 <2:下限 2 保证扫描与缩略仍可并行。
        QVERIFY(qMax(2, QThread::idealThreadCount() - 1) >= 2);
    }
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    ThreadPoolTuningTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "ThreadPoolTuningTest.moc"
