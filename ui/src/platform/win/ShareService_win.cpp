#include "UiShellBackend.h"
#include "Win32ApartmentSupport.h"

#include <QDir>
#include <QFileInfo>
#include <QString>

#include <qt_windows.h>

#include <roapi.h>
#include <shobjidl_core.h>
#include <winrt/Windows.ApplicationModel.DataTransfer.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Storage.h>
#include <winrt/base.h>

#include <algorithm>
#include <cstdint>
#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace janus::ui::platform {
namespace {

namespace data_transfer = winrt::Windows::ApplicationModel::DataTransfer;
namespace foundation = winrt::Windows::Foundation;
namespace storage = winrt::Windows::Storage;
namespace streams = winrt::Windows::Storage::Streams;

using DataPackage = data_transfer::DataPackage;
using DataRequest = data_transfer::DataRequest;
using DataRequestDeferral = data_transfer::DataRequestDeferral;
using DataRequestedEventArgs = data_transfer::DataRequestedEventArgs;
using DataTransferManager = data_transfer::DataTransferManager;

constexpr wchar_t kShareDescription[] = L"Image shared from JanusPic";
constexpr wchar_t kShareDataError[] = L"JanusPic could not access the image to share it.";

struct ShareContent {
    std::uint64_t requestId = 0;
    std::wstring filePath;
    std::wstring title;
};

class ShareRequestQueue final {
public:
    void push(ShareContent content) {
        const std::lock_guard<std::mutex> lock(mutex_);
        requests_.push_back(std::move(content));
    }

    std::optional<ShareContent> takeNext() {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (requests_.empty()) return std::nullopt;
        ShareContent content = std::move(requests_.front());
        requests_.pop_front();
        return content;
    }

    void remove(std::uint64_t requestId) {
        const std::lock_guard<std::mutex> lock(mutex_);
        const auto request = std::find_if(
            requests_.begin(), requests_.end(),
            [requestId](const ShareContent& content) { return content.requestId == requestId; });
        if (request != requests_.end()) requests_.erase(request);
    }

    void clear() {
        const std::lock_guard<std::mutex> lock(mutex_);
        requests_.clear();
    }

private:
    std::mutex mutex_;
    std::deque<ShareContent> requests_;
};

void failRequest(const DataRequest& request) noexcept {
    if (!request) return;
    try {
        request.FailWithDisplayText(kShareDataError);
    } catch (...) {
        (void)winrt::to_hresult();
    }
}

void completeDeferral(DataRequestDeferral& deferral) noexcept {
    if (!deferral) return;
    DataRequestDeferral pending = std::exchange(deferral, nullptr);
    try {
        pending.Complete();
    } catch (...) {
        (void)winrt::to_hresult();
    }
}

class DeferredShareRequest final {
public:
    DeferredShareRequest(DataRequest request, DataPackage data, DataRequestDeferral deferral,
                         std::wstring filePath)
        : request_(std::move(request)), data_(std::move(data)), deferral_(std::move(deferral)),
          filePath_(std::move(filePath)) {}

    ~DeferredShareRequest() { completeDeferral(deferral_); }

    void start(const std::shared_ptr<DeferredShareRequest>& self) {
        fileOperation_ = storage::StorageFile::GetFileFromPathAsync(filePath_);
        fileOperation_.Completed(
            [self](const foundation::IAsyncOperation<storage::StorageFile>& operation,
                   foundation::AsyncStatus status) noexcept {
                self->fileOperation_ = nullptr;
                if (status != foundation::AsyncStatus::Completed) {
                    failRequest(self->request_);
                    completeDeferral(self->deferral_);
                    return;
                }
                try {
                    const storage::StorageFile file = operation.GetResults();
                    const std::vector<storage::IStorageItem> items{file};
                    const streams::RandomAccessStreamReference imageStream =
                        streams::RandomAccessStreamReference::CreateFromFile(file);
                    self->data_.SetStorageItems(items, true);
                    self->data_.Properties().Thumbnail(imageStream);
                    self->data_.SetBitmap(imageStream);
                } catch (...) {
                    failRequest(self->request_);
                }
                completeDeferral(self->deferral_);
            });
    }

private:
    DataRequest request_{nullptr};
    DataPackage data_{nullptr};
    DataRequestDeferral deferral_{nullptr};
    std::wstring filePath_;
    foundation::IAsyncOperation<storage::StorageFile> fileOperation_{nullptr};
};

void populateShareData(const std::shared_ptr<ShareRequestQueue>& requests,
                       const DataRequestedEventArgs& args) noexcept {
    DataRequest request{nullptr};
    DataRequestDeferral deferral{nullptr};
    std::shared_ptr<DeferredShareRequest> deferredRequest;
    try {
        request = args.Request();
        std::optional<ShareContent> content = requests->takeNext();
        if (!content) {
            failRequest(request);
            return;
        }
        const DataPackage data = request.Data();
        data.Properties().Title(content->title);
        data.Properties().Description(kShareDescription);
        data.RequestedOperation(data_transfer::DataPackageOperation::Copy);

        deferral = request.GetDeferral();
        deferredRequest = std::make_shared<DeferredShareRequest>(
            request, data, deferral, std::move(content->filePath));
        deferral = nullptr;
        deferredRequest->start(deferredRequest);
    } catch (...) {
        failRequest(request);
        deferredRequest.reset();
        completeDeferral(deferral);
    }
}

class Win32ShareService final : public janus::spi::IShareService {
public:
    ~Win32ShareService() override { releaseManager(); }

    bool isSupported() const noexcept override { return true; }

    Status shareFiles(const janus::spi::NativeWindowHandle& owner,
                      const std::vector<std::string>& filePaths,
                      int32_t& outNativeError,
                      std::string& outDetail) override {
        outNativeError = 0;
        outDetail.clear();
        if (!apartment_.usable()) {
            outNativeError = int32_t(apartment_.result());
            return Status::InitFailed;
        }

        HWND hwnd = nullptr;
        if (owner.kind == janus::spi::NativeWindowHandle::Kind::Win32Hwnd && owner.handle != 0) {
            hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(owner.handle));
        }
        if (!hwnd || !IsWindow(hwnd)) {
            return Status::InvalidOwner;
        }

        if (filePaths.empty()) {
            return Status::FileMissing;
        }
        const QString firstPath = QString::fromUtf8(filePaths.front().data(),
                                                    qsizetype(filePaths.front().size()));
        const QFileInfo fileInfo(firstPath);
        if (!fileInfo.isFile()) {
            return Status::FileMissing;
        }

        const std::uint64_t requestId = nextRequestId_++;
        ShareContent content;
        content.requestId = requestId;
        content.filePath =
            QDir::toNativeSeparators(QDir::cleanPath(fileInfo.absoluteFilePath())).toStdWString();
        content.title = fileInfo.fileName().toStdWString();

        try {
            ensureManager(hwnd);
            requests_->push(std::move(content));
            winrt::check_hresult(interop_->ShowShareUIForWindow(hwnd));
            return Status::Ok;
        } catch (const winrt::hresult_error& error) {
            requests_->remove(requestId);
            outNativeError = int32_t(error.code());
            const QByteArray msgUtf8 =
                QString::fromWCharArray(error.message().c_str()).trimmed().toUtf8();
            outDetail.assign(msgUtf8.constData(), size_t(msgUtf8.size()));
            return Status::Failed;
        } catch (const std::exception& error) {
            requests_->remove(requestId);
            const QByteArray msgUtf8 = QString::fromLocal8Bit(error.what()).toUtf8();
            outDetail.assign(msgUtf8.constData(), size_t(msgUtf8.size()));
            return Status::Failed;
        } catch (...) {
            requests_->remove(requestId);
            return Status::Failed;
        }
    }

private:
    void ensureManager(HWND owner) {
        if (owner_ == owner && manager_ && interop_) return;
        releaseManager();
        requests_->clear();

        auto interop =
            winrt::get_activation_factory<DataTransferManager, IDataTransferManagerInterop>();
        DataTransferManager manager{nullptr};
        winrt::check_hresult(interop->GetForWindow(
            owner, winrt::guid_of<data_transfer::IDataTransferManager>(), winrt::put_abi(manager)));
        if (!manager) winrt::throw_hresult(E_UNEXPECTED);

        const winrt::event_token token = manager.DataRequested(
            [requests = requests_](const DataTransferManager&,
                                   const DataRequestedEventArgs& args) noexcept {
                populateShareData(requests, args);
            });
        interop_ = std::move(interop);
        manager_ = std::move(manager);
        dataRequestedToken_ = token;
        dataRequestedSubscribed_ = true;
        owner_ = owner;
    }

    void releaseManager() noexcept {
        if (manager_ && dataRequestedSubscribed_) {
            try {
                manager_.DataRequested(dataRequestedToken_);
            } catch (...) {
            }
        }
        dataRequestedSubscribed_ = false;
        dataRequestedToken_ = {};
        manager_ = nullptr;
        interop_ = nullptr;
        owner_ = nullptr;
    }

    janus::ui::win32::WinRtApartmentScope apartment_{janus::ui::win32::WinRtApartmentModel::Sta};
    HWND owner_ = nullptr;
    winrt::com_ptr<IDataTransferManagerInterop> interop_;
    DataTransferManager manager_{nullptr};
    winrt::event_token dataRequestedToken_{};
    bool dataRequestedSubscribed_ = false;
    std::shared_ptr<ShareRequestQueue> requests_ = std::make_shared<ShareRequestQueue>();
    std::uint64_t nextRequestId_ = 1;
};

}  // namespace

std::shared_ptr<janus::spi::IShareService> createDefaultShareService() {
    return std::make_shared<Win32ShareService>();
}

}  // namespace janus::ui::platform
