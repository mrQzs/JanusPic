#include "UiShellBackend.h"

#include <QByteArray>
#include <QString>

#include <qt_windows.h>
#include <winspool.h>

#include <string>

namespace janus::ui::platform {
namespace {

class Win32PrinterStatusService final : public janus::spi::IPrinterStatusService {
public:
    PrinterProblem probePrinterProblem(std::string_view printerName) override {
        const QString qName = QString::fromUtf8(printerName.data(), qsizetype(printerName.size()));
        HANDLE printer = nullptr;
        std::wstring name = qName.toStdWString();
        if (!OpenPrinterW(name.data(), &printer, nullptr)) {
            return PrinterProblem::None;
        }
        DWORD needed = 0;
        GetPrinterW(printer, 2, nullptr, 0, &needed);
        QByteArray buffer(int(needed), 0);
        PrinterProblem problem = PrinterProblem::None;
        if (needed && GetPrinterW(printer, 2, reinterpret_cast<LPBYTE>(buffer.data()), needed, &needed)) {
            const auto* info = reinterpret_cast<const PRINTER_INFO_2W*>(buffer.constData());
            const DWORD s = info->Status;
            if ((info->Attributes & PRINTER_ATTRIBUTE_WORK_OFFLINE) || (s & PRINTER_STATUS_OFFLINE))
                problem = PrinterProblem::Offline;
            else if (s & PRINTER_STATUS_PAPER_OUT)
                problem = PrinterProblem::PaperOut;
            else if (s & PRINTER_STATUS_PAPER_JAM)
                problem = PrinterProblem::PaperJam;
            else if (s & PRINTER_STATUS_DOOR_OPEN)
                problem = PrinterProblem::DoorOpen;
            else if (s & PRINTER_STATUS_NO_TONER)
                problem = PrinterProblem::NoToner;
            else if (s & PRINTER_STATUS_USER_INTERVENTION)
                problem = PrinterProblem::UserIntervention;
            else if (s & (PRINTER_STATUS_ERROR | PRINTER_STATUS_NOT_AVAILABLE))
                problem = PrinterProblem::Error;
        }
        ClosePrinter(printer);
        return problem;
    }

    uint32_t lastPrintErrorCode() const noexcept override {
        return uint32_t(GetLastError());
    }
};

}  // namespace

std::shared_ptr<janus::spi::IPrinterStatusService> createDefaultPrinterStatusService() {
    return std::make_shared<Win32PrinterStatusService>();
}

}  // namespace janus::ui::platform
