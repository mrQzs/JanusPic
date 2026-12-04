#import <AppKit/AppKit.h>
#import <objc/runtime.h>

#include "../../AppPlatformBootstrap.h"

#include <QCoreApplication>
#include <QDir>
#include <QGuiApplication>
#include <QMetaObject>

#include <mutex>

namespace janus::app {
namespace {

std::mutex& reopenMutex() {
    static std::mutex m;
    return m;
}

std::function<void()>& reopenCallback() {
    static std::function<void()> cb;
    return cb;
}

using ReopenImpFn = BOOL (*)(id, SEL, NSApplication*, BOOL);
ReopenImpFn g_origReopenImp = nullptr;
bool g_reopenHookInstalled = false;

void dispatchReopenCallback() {
    std::function<void()> cb;
    {
        std::lock_guard<std::mutex> lock(reopenMutex());
        cb = reopenCallback();
    }
    if (!cb) return;
    if (QCoreApplication* app = QCoreApplication::instance()) {
        QMetaObject::invokeMethod(app, [cb = std::move(cb)]() { cb(); }, Qt::QueuedConnection);
    }
}

BOOL janusApplicationShouldHandleReopen(id self, SEL cmd, NSApplication* app, BOOL hasVisibleWindows) {
    if (!hasVisibleWindows) {
        dispatchReopenCallback();
    }
    if (g_origReopenImp) {
        return g_origReopenImp(self, cmd, app, hasVisibleWindows);
    }
    return YES;
}

void installDockReopenHook() {
    if (g_reopenHookInstalled) return;
    if (!QGuiApplication::instance()
        || QGuiApplication::platformName().compare(QLatin1String("cocoa"), Qt::CaseInsensitive) != 0) {
        return;
    }
    @autoreleasepool {
        id delegate = [[NSApplication sharedApplication] delegate];
        if (!delegate) return;
        Class cls = object_getClass(delegate);
        if (!cls) return;
        SEL sel = @selector(applicationShouldHandleReopen:hasVisibleWindows:);
        Method m = class_getInstanceMethod(cls, sel);
        if (m) {
            g_origReopenImp = reinterpret_cast<ReopenImpFn>(
                method_setImplementation(m, reinterpret_cast<IMP>(&janusApplicationShouldHandleReopen)));
        } else {
            class_addMethod(cls, sel,
                            reinterpret_cast<IMP>(&janusApplicationShouldHandleReopen), "B@:@B");
        }
        g_reopenHookInstalled = true;
    }
}

}  // namespace

AppPlatformBootstrap::Scope AppPlatformBootstrap::beforeApplicationInit(int& /*argc*/, char** /*argv*/) {
    return Scope{&installDockReopenHook};
}

bool AppPlatformBootstrap::hasCommandLineOutput(bool /*error*/) {
    return true;
}

void AppPlatformBootstrap::setReopenHandler(std::function<void()> handler) {
    std::lock_guard<std::mutex> lock(reopenMutex());
    reopenCallback() = std::move(handler);
}

QStringList PlatformPaths::pluginSearchDirectories() {
    const QString appDir = QCoreApplication::applicationDirPath();
    return {
        QDir(appDir).absoluteFilePath(QStringLiteral("../Resources/plugins")),
        QDir(appDir).absoluteFilePath(QStringLiteral("../PlugIns/plugins")),
        QDir(appDir).absoluteFilePath(QStringLiteral("plugins")),
    };
}

}  // namespace janus::app
