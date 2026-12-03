#include "janus/base/Logger.h"

#include <QScopeGuard>
#include <QtTest>

namespace {
QByteArray capturedCategory;
QString capturedMessage;

void capture(QtMsgType, const QMessageLogContext& context, const QString& message) {
    capturedCategory = context.category;
    capturedMessage = message;
}
} // namespace

class LoggerTest final : public QObject {
    Q_OBJECT
private slots:
    void categoryStorageLivesThroughMessageDelivery() {
        const auto previous = qInstallMessageHandler(capture);
        const auto restore = qScopeGuard([previous] { qInstallMessageHandler(previous); });
        for (int i = 0; i < 32; ++i) {
            const QString category = QStringLiteral("janus.ci.日志类别.%1.").arg(i)
                                     + QString(128, QLatin1Char('x'));
            const QString message = QStringLiteral("message %1").arg(i);
            janus::base::Logger::instance().info(category, message);
            QCOMPARE(capturedCategory, category.toUtf8());
            QCOMPARE(capturedMessage, message);
        }
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(Logger, LoggerTest)
#include "LoggerTest.moc"
