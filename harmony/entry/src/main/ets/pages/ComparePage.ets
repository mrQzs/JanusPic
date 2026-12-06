import { router } from '@kit.ArkUI';
import { JanusNativeBridge } from '../bridge/JanusNativeBridge';
import { JanusThemeMode, ThemeManager } from '../theme/ThemeManager';

@Entry
@Component
struct ComparePage {
  @StorageProp('themeMode') themeMode: JanusThemeMode = 'light';
  @State private quadMode: boolean = false;
  @State private zoom: number = 1.0;
  @State private panX: number = 0.0;
  @State private panY: number = 0.0;
  private baseZoom: number = 1.0;
  private basePanX: number = 0.0;
  private basePanY: number = 0.0;

  private syncAllSlots(): void {
    const slots = this.quadMode
      ? ['compareCanvas0', 'compareCanvas1', 'compareCanvas2', 'compareCanvas3']
      : ['compareCanvas0', 'compareCanvas1'];
    for (const s of slots) {
      JanusNativeBridge.viewportUpdateTransform(this.zoom, this.panX, this.panY, 1.0, false, s);
    }
  }

  build() {
    Column() {
      Row({ space: 8 }) {
        Button('Back')
          .height(28)
          .accessibilityText('Back to Viewer')
          .onClick(() => router.back())
        Text('Compare')
          .fontSize(13)
          .fontColor(ThemeManager.instance().palette(this.themeMode).Text)
          .layoutWeight(1)
        Button(this.quadMode ? '4-Up' : '2-Up')
          .height(28)
          .accessibilityText('Switch 2-Up or 4-Up Compare Layout')
          .onClick(() => {
            this.quadMode = !this.quadMode;
            this.syncAllSlots();
          })
        Button('Reset Sync')
          .height(28)
          .accessibilityText('Reset Synchronized Viewport')
          .onClick(() => {
            this.zoom = 1.0;
            this.panX = 0.0;
            this.panY = 0.0;
            this.syncAllSlots();
          })
      }
      .width('100%')
      .height(42)
      .padding({ left: 12, right: 12 })
      .backgroundColor(ThemeManager.instance().palette(this.themeMode).SurfaceRaised)

      Grid() {
        GridItem() {
          XComponent({ id: 'compareCanvas0', type: 'surface', libraryname: 'janus_napi' })
            .width('100%')
            .height('100%')
            .accessibilityText('Compare Slot 1')
        }
        GridItem() {
          XComponent({ id: 'compareCanvas1', type: 'surface', libraryname: 'janus_napi' })
            .width('100%')
            .height('100%')
            .accessibilityText('Compare Slot 2')
        }
        if (this.quadMode) {
          GridItem() {
            XComponent({ id: 'compareCanvas2', type: 'surface', libraryname: 'janus_napi' })
              .width('100%')
              .height('100%')
              .accessibilityText('Compare Slot 3')
          }
          GridItem() {
            XComponent({ id: 'compareCanvas3', type: 'surface', libraryname: 'janus_napi' })
              .width('100%')
              .height('100%')
              .accessibilityText('Compare Slot 4')
          }
        }
      }
      .columnsTemplate('1fr 1fr')
      .rowsTemplate(this.quadMode ? '1fr 1fr' : '1fr')
      .columnsGap(4)
      .rowsGap(4)
      .layoutWeight(1)
      .width('100%')
      .backgroundColor(ThemeManager.instance().palette(this.themeMode).Stage)
      .gesture(
        GestureGroup(GestureMode.Parallel,
          PinchGesture()
            .onActionStart(() => {
              this.baseZoom = this.zoom;
            })
            .onActionUpdate((ev: GestureEvent) => {
              this.zoom = Math.max(0.1, Math.min(16.0, this.baseZoom * ev.scale));
              this.syncAllSlots();
            }),
          PanGesture()
            .onActionStart(() => {
              this.basePanX = this.panX;
              this.basePanY = this.panY;
            })
            .onActionUpdate((ev: GestureEvent) => {
              this.panX = this.basePanX + ev.offsetX;
              this.panY = this.basePanY + ev.offsetY;
              this.syncAllSlots();
            })
        )
      )
    }
    .width('100%')
    .height('100%')
    .backgroundColor(ThemeManager.instance().palette(this.themeMode).Surface)
  }
}
