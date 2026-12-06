import { router } from '@kit.ArkUI';
import { JanusNativeBridge } from '../bridge/JanusNativeBridge';
import { JanusThemeMode, ThemeManager } from '../theme/ThemeManager';

@Entry
@Component
struct DualPage {
  @StorageProp('themeMode') themeMode: JanusThemeMode = 'light';
  @State private coverAlone: boolean = true;
  @State private rtlReading: boolean = false;
  @State private zoom: number = 1.0;

  private syncBothCanvases(): void {
    JanusNativeBridge.viewportUpdateTransform(this.zoom, 0, 0, 1.0, true, 'dualLeftCanvas');
    JanusNativeBridge.viewportUpdateTransform(this.zoom, 0, 0, 1.0, true, 'dualRightCanvas');
  }

  build() {
    Column() {
      Row({ space: 8 }) {
        Button('Back')
          .height(28)
          .accessibilityText('Back to Main Viewer')
          .onClick(() => router.back())
        Text('Dual Page Reader')
          .fontSize(13)
          .fontColor(ThemeManager.instance().palette(this.themeMode).Text)
          .layoutWeight(1)
        Button(this.coverAlone ? 'Cover Alone: On' : 'Cover Alone: Off')
          .height(28)
          .accessibilityText('Toggle Cover Alone Mode')
          .onClick(() => {
            this.coverAlone = !this.coverAlone;
            this.syncBothCanvases();
          })
        Button(this.rtlReading ? 'RTL' : 'LTR')
          .height(28)
          .accessibilityText('Toggle Reading Direction')
          .onClick(() => {
            this.rtlReading = !this.rtlReading;
            this.syncBothCanvases();
          })
        Button('Prev Spread')
          .height(28)
          .accessibilityText('Previous Spread')
          .onClick(() => JanusNativeBridge.navigatePrevious())
        Button('Next Spread')
          .height(28)
          .accessibilityText('Next Spread')
          .onClick(() => JanusNativeBridge.navigateNext())
      }
      .width('100%')
      .height(42)
      .padding({ left: 12, right: 12 })
      .backgroundColor(ThemeManager.instance().palette(this.themeMode).SurfaceRaised)

      Row({ space: 4 }) {
        XComponent({
          id: this.rtlReading ? 'dualRightCanvas' : 'dualLeftCanvas',
          type: 'surface',
          libraryname: 'janus_napi'
        })
          .layoutWeight(1)
          .height('100%')
          .accessibilityText('Dual Page Left Canvas')

        XComponent({
          id: this.rtlReading ? 'dualLeftCanvas' : 'dualRightCanvas',
          type: 'surface',
          libraryname: 'janus_napi'
        })
          .layoutWeight(1)
          .height('100%')
          .accessibilityText('Dual Page Right Canvas')
      }
      .layoutWeight(1)
      .width('100%')
      .backgroundColor(ThemeManager.instance().palette(this.themeMode).Stage)
    }
    .width('100%')
    .height('100%')
    .backgroundColor(ThemeManager.instance().palette(this.themeMode).Surface)
  }
}
