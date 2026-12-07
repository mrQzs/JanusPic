import { router } from '@kit.ArkUI';
import { DocumentSnapshot, JanusNativeBridge } from '../bridge/JanusNativeBridge';
import { MetalBar } from '../components/MetalBar';
import { PluginParamSheet } from '../components/PluginParamSheet';
import { JanusThemeMode, ThemeManager } from '../theme/ThemeManager';

@Entry
@Component
struct MainViewerPage {
  @StorageProp('themeMode') themeMode: JanusThemeMode = 'light';
  @StorageProp('docState') docState: DocumentSnapshot = {
    isOpen: false,
    path: '',
    width: 0,
    height: 0,
    currentPage: 0,
    pageCount: 1,
    isDownscaled: false,
    isHdr: false,
    stateRevision: 0,
    colorBadgeText: 'sRGB',
    canUndo: false,
    canRedo: false,
    isModified: false,
    editorRevision: 0,
  };
  @State private zoom: number = 1.0;
  @State private panX: number = 0.0;
  @State private panY: number = 0.0;
  @State private fitToWindow: boolean = true;
  @State private showParamSheet: boolean = false;
  @State private isFullScreenOverlay: boolean = false;
  @State private renderBackend: string = 'CPU';
  private baseZoom: number = 1.0;
  private basePanX: number = 0.0;
  private basePanY: number = 0.0;
  private readonly backendEventListener = (topic: string, payload: string): void => {
    if (topic !== 'renderer.backend') {
      return;
    }
    try {
      const parsed = JSON.parse(payload) as Record<string, string>;
      if (parsed.surfaceId === 'janusCanvas' && parsed.backend) {
        this.renderBackend = parsed.backend;
      }
    } catch {
      this.renderBackend = JanusNativeBridge.getRenderBackend('janusCanvas');
    }
  };

  aboutToAppear(): void {
    this.renderBackend = JanusNativeBridge.getRenderBackend('janusCanvas');
    JanusNativeBridge.addEventListener(this.backendEventListener);
  }

  aboutToDisappear(): void {
    JanusNativeBridge.removeEventListener(this.backendEventListener);
  }

  onPageShow(): void {
    this.renderBackend = JanusNativeBridge.getRenderBackend('janusCanvas');
    JanusNativeBridge.requestRender('janusCanvas');
  }

  private pushTransform(): void {
    JanusNativeBridge.viewportUpdateTransform(
      this.zoom, this.panX, this.panY, 1.0, this.fitToWindow, 'janusCanvas'
    );
  }

  private async openImageFromPicker(): Promise<void> {
    const uris = await JanusNativeBridge.pickAndPersistImages();
    if (uris.length > 0) {
      await JanusNativeBridge.openFile(uris[0]);
      this.zoom = 1.0;
      this.panX = 0.0;
      this.panY = 0.0;
      this.fitToWindow = true;
      this.pushTransform();
      this.renderBackend = JanusNativeBridge.getRenderBackend('janusCanvas');
    }
  }

  build() {
    Column() {
      if (!this.isFullScreenOverlay) {
        MetalBar({
          title: this.docState.isOpen ? this.docState.path : 'JanusPic',
          canUndo: this.docState.canUndo,
          canRedo: this.docState.canRedo,
          onOpenFile: () => { this.openImageFromPicker(); },
          onOpenBrowser: () => { router.pushUrl({ url: 'pages/BrowserPage' }); },
          onOpenDual: () => { router.pushUrl({ url: 'pages/DualPage' }); },
          onOpenCompare: () => { router.pushUrl({ url: 'pages/ComparePage' }); },
          onOpenTools: () => { this.showParamSheet = !this.showParamSheet; },
          onUndo: () => { JanusNativeBridge.undo(); },
          onRedo: () => { JanusNativeBridge.redo(); },
          onOpenSettings: () => { router.pushUrl({ url: 'pages/SettingsPage' }); }
        })
      }

      Row() {
        Stack({ alignContent: Alignment.Bottom }) {
          // Native surface component: <XComponent id="janusCanvas" type="surface" libraryname="janus_napi" />
          XComponent({
            id: 'janusCanvas',
            type: 'surface',
            libraryname: 'janus_napi'
          })
            .width('100%')
            .height('100%')
            .focusable(true)
            .accessibilityText('Image Viewer Canvas')
            .gesture(
              GestureGroup(GestureMode.Parallel,
                PinchGesture()
                  .onActionStart(() => {
                    this.baseZoom = this.zoom;
                  })
                  .onActionUpdate((event: GestureEvent) => {
                    this.fitToWindow = false;
                    this.zoom = Math.max(0.1, Math.min(16.0, this.baseZoom * event.scale));
                    this.pushTransform();
                  }),
                PanGesture()
                  .onActionStart(() => {
                    this.basePanX = this.panX;
                    this.basePanY = this.panY;
                  })
                  .onActionUpdate((event: GestureEvent) => {
                    this.panX = this.basePanX + event.offsetX;
                    this.panY = this.basePanY + event.offsetY;
                    this.pushTransform();
                  }),
                TapGesture({ count: 2 })
                  .onAction(() => {
                    this.fitToWindow = !this.fitToWindow;
                    this.zoom = 1.0;
                    this.panX = 0.0;
                    this.panY = 0.0;
                    this.pushTransform();
                  })
              )
            )
            .onMouse((event: MouseEvent) => {
              if (event.action === MouseAction.Move && event.button === MouseButton.Left) {
                this.pushTransform();
              }
            })
            .onKeyEvent((event: KeyEvent) => {
              if (event.type !== KeyType.Down) {
                return;
              }
              if (event.keyCode === 2014) {
                JanusNativeBridge.navigatePrevious();
              } else if (event.keyCode === 2015) {
                JanusNativeBridge.navigateNext();
              }
            })

          Row({ space: 8 }) {
            Button('Prev')
              .height(30)
              .fontSize(12)
              .accessibilityText('Previous Image')
              .onClick(() => JanusNativeBridge.navigatePrevious())
            Button('Fit')
              .height(30)
              .fontSize(12)
              .accessibilityText('Fit Image to Window')
              .onClick(() => {
                this.fitToWindow = true;
                this.zoom = 1.0;
                this.panX = 0;
                this.panY = 0;
                this.pushTransform();
              })
            Button('1:1')
              .height(30)
              .fontSize(12)
              .accessibilityText('Zoom 100 Percent')
              .onClick(() => {
                this.fitToWindow = false;
                this.zoom = 1.0;
                this.pushTransform();
              })
            Button('Next')
              .height(30)
              .fontSize(12)
              .accessibilityText('Next Image')
              .onClick(() => JanusNativeBridge.navigateNext())
            Button(this.isFullScreenOverlay ? 'Exit Full' : 'Full')
              .height(30)
              .fontSize(12)
              .accessibilityText('Toggle Fullscreen Bar')
              .onClick(() => { this.isFullScreenOverlay = !this.isFullScreenOverlay; })
          }
          .padding({ left: 12, right: 12, top: 6, bottom: 6 })
          .margin({ bottom: 12 })
          .borderRadius(10)
          .backgroundColor('#CC121417')
        }
        .layoutWeight(1)
        .height('100%')
        .backgroundColor(ThemeManager.instance().palette(this.themeMode).Stage)

        if (this.showParamSheet) {
          PluginParamSheet({
            stateRevision: this.docState.stateRevision,
            onPreviewTool: async (toolId: string, params: Record<string, Object>, rev: number) => {
              await JanusNativeBridge.applyTool(toolId, params, rev);
              JanusNativeBridge.requestRender('janusCanvas');
            },
            onApplied: () => JanusNativeBridge.requestRender('janusCanvas'),
            onClose: () => { this.showParamSheet = false; }
          })
        }
      }
      .layoutWeight(1)
      .width('100%')

      if (!this.isFullScreenOverlay) {
        Row({ space: 12 }) {
          Text(`${this.docState.width}x${this.docState.height}`)
            .fontSize(11)
            .fontColor(ThemeManager.instance().statusMetal(this.themeMode).ink)
          Text(`${Math.round(this.zoom * 100)}%`)
            .fontSize(11)
            .fontColor(ThemeManager.instance().statusMetal(this.themeMode).ink)
          Text(this.docState.colorBadgeText)
            .fontSize(11)
            .fontColor(ThemeManager.instance().statusMetal(this.themeMode).ink)
          Text(this.renderBackend)
            .fontSize(11)
            .fontColor(ThemeManager.instance().statusMetal(this.themeMode).ink)
        }
        .width('100%')
        .height(24)
        .padding({ left: 12, right: 12 })
        .linearGradient({
          direction: GradientDirection.Right,
          colors: ThemeManager.instance().statusMetal(this.themeMode).bands.map(
            (b): [ResourceColor, number] => [b.hex, b.pos]
          )
        })
        .border({
          width: { top: 1 },
          color: ThemeManager.instance().statusMetal(this.themeMode).edge
        })
      }
    }
    .width('100%')
    .height('100%')
    .backgroundColor(ThemeManager.instance().palette(this.themeMode).Surface)
  }
}
