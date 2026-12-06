import { AbilityConstant, UIAbility, Want } from '@kit.AbilityKit';
import { window } from '@kit.ArkUI';
import { JanusNativeBridge } from '../bridge/JanusNativeBridge';
import { ThemeManager } from '../theme/ThemeManager';

export default class MainAbility extends UIAbility {
  private applyWindowStyle(windowStage: window.WindowStage): void {
    windowStage.getMainWindow((err, win) => {
      if (err.code || !win) {
        return;
      }
      win.setWindowDecorVisible(false);
      win.setWindowLayoutFullScreen(true);
    });
  }

  onCreate(want: Want, _launchParam: AbilityConstant.LaunchParam): void {
    ThemeManager.instance().loadFromContext(this.context);
    JanusNativeBridge.init(this.context.filesDir, this.context.cacheDir);
    JanusNativeBridge.syncDisplayProfile();
    if (want.uri && want.uri.length > 0) {
      AppStorage.setOrCreate('pendingUri', want.uri);
      JanusNativeBridge.openFile(want.uri);
    }
  }

  onNewWant(want: Want, _launchParam: AbilityConstant.LaunchParam): void {
    if (want.uri && want.uri.length > 0) {
      AppStorage.setOrCreate('pendingUri', want.uri);
      JanusNativeBridge.openFile(want.uri);
    }
  }

  onWindowStageCreate(windowStage: window.WindowStage): void {
    this.applyWindowStyle(windowStage);
    windowStage.loadContent('pages/MainViewerPage');
  }

  onDestroy(): void {
    JanusNativeBridge.dispose();
  }
}
