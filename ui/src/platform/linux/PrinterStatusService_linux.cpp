#include "UiShellBackend.h"

#include <QByteArray>
#include <QString>

#include <cups/cups.h>
#include <cerrno>
#include <string>

namespace janus::ui::platform {
namespace {

class LinuxPrinterStatusService final : public janus::spi::IPrinterStatusService {
public:
    PrinterProblem probePrinterProblem(std::string_view printerName) override {
        m_lastError = 0;
        const QString qName = QString::fromUtf8(printerName.data(), qsizetype(printerName.size())).trimmed();
        if (qName.isEmpty()) {
            return PrinterProblem::None;
        }

        cups_dest_t* dests = nullptr;
        const int count = cupsGetDests(&dests);
        if (count <= 0 || !dests) {
            m_lastError = uint32_t(cupsLastError());
            return PrinterProblem::None;
        }

        const QByteArray nameUtf8 = qName.toUtf8();
        cups_dest_t* dest = cupsGetDest(nameUtf8.constData(), nullptr, count, dests);
        PrinterProblem problem = PrinterProblem::None;
        if (dest) {
            const char* reasons = cupsGetOption("printer-state-reasons", dest->num_options, dest->options);
            const char* stateStr = cupsGetOption("printer-state", dest->num_options, dest->options);
            const QString r = reasons ? QString::fromUtf8(reasons).toLower() : QString();
            const int state = stateStr ? QString::fromUtf8(stateStr).toInt() : 0; // 5 = stopped

            if (r.contains(QLatin1String("offline"))) {
                problem = PrinterProblem::Offline;
            } else if (r.contains(QLatin1String("media-empty")) || r.contains(QLatin1String("media-needed"))) {
                problem = PrinterProblem::PaperOut;
            } else if (r.contains(QLatin1String("media-jam"))) {
                problem = PrinterProblem::PaperJam;
            } else if (r.contains(QLatin1String("cover-open")) || r.contains(QLatin1String("door-open"))) {
                problem = PrinterProblem::DoorOpen;
            } else if (r.contains(QLatin1String("toner-empty")) || r.contains(QLatin1String("marker-supply-empty"))) {
                problem = PrinterProblem::NoToner;
            } else if (r.contains(QLatin1String("paused"))) {
                problem = PrinterProblem::UserIntervention;
            } else if (state == 5 && !r.isEmpty() && r != QLatin1String("none")) {
                problem = PrinterProblem::Error;
            }
        }
        cupsFreeDests(count, dests);
        return problem;
    }

    uint32_t lastPrintErrorCode() const noexcept override {
        return m_lastError;
    }

private:
    uint32_t m_lastError = 0;
};

}  // namespace

std::shared_ptr<janus::spi::IPrinterStatusService> createDefaultPrinterStatusService() {
    return std::make_shared<LinuxPrinterStatusService>();
}

}  // namespace janus::ui::platform
