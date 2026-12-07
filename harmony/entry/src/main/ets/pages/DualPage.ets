import { router } from '@kit.ArkUI';
import { DocumentSnapshot, JanusNativeBridge } from '../bridge/JanusNativeBridge';
import { JanusThemeMode, ThemeManager } from '../theme/ThemeManager';

@Entry
@Component
struct DualPage {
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
  @State private coverAlone: boolean = true;
  @State private rtlReading: boolean = false;
  @State private zoom: number = 1.0;

  aboutToAppear(): void {
    this.syncBothCanvases();
  }

  private syncBothCanvases(currentPage: number = this.docState.currentPage): void {
    const firstOffset = 0;
    const secondOffset = (this.coverAlone && currentPage === 0) ? -1 : 1;
    const leftOffset = this.rtlReading ? secondOffset : firstOffset;
    const rightOffset = this.rtlReading ? firstOffset : secondOffset;
    JanusNativeBridge.viewportUpdateTransform(this.zoom, 0, 0, 1.0, true, 'dualLeftCanvas', leftOffset);
    JanusNativeBridge.viewportUpdateTransform(this.zoom, 0, 0, 1.0, true, 'dualRightCanvas', rightOffset);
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
          .onClick(async () => {
            this.coverAlone = !this.coverAlone;
            const cur = this.docState.currentPage;
            const needsSnap = this.docState.pageCount > 1 &&
              ((this.coverAlone && cur >= 2 && cur % 2 === 0) ||
                (!this.coverAlone && cur > 0 && cur % 2 === 1));
            if (needsSnap) {
              const snap = await JanusNativeBridge.setCurrentPage(cur - 1);
              this.syncBothCanvases(snap.currentPage);
            } else {
              this.syncBothCanvases();
            }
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
          .onClick(async () => {
            if (this.docState.pageCount > 1 && this.docState.currentPage > 0) {
              const step = (this.coverAlone && this.docState.currentPage === 1) ? 1 : 2;
              const prevPage = Math.max(0, this.docState.currentPage - step);
              const snap = await JanusNativeBridge.setCurrentPage(prevPage);
              this.syncBothCanvases(snap.currentPage);
            } else {
              const snap = await JanusNativeBridge.navigatePrevious();
              this.syncBothCanvases(snap.currentPage);
            }
          })
        Button('Next Spread')
          .height(28)
          .accessibilityText('Next Spread')
          .onClick(async () => {
            const step = (this.coverAlone && this.docState.currentPage === 0) ? 1 : 2;
            if (this.docState.pageCount > 1 && this.docState.currentPage + step < this.docState.pageCount) {
              const snap = await JanusNativeBridge.setCurrentPage(this.docState.currentPage + step);
              this.syncBothCanvases(snap.currentPage);
            } else {
              const snap = await JanusNativeBridge.navigateNext();
              this.syncBothCanvases(snap.currentPage);
            }
          })
      }
      .width('100%')
      .height(42)
      .padding({ left: 12, right: 12 })
      .backgroundColor(ThemeManager.instance().palette(this.themeMode).SurfaceRaised)

      Row({ space: 4 }) {
        XComponent({
          id: 'dualLeftCanvas',
          type: 'surface',
          libraryname: 'janus_napi'
        })
          .layoutWeight(1)
          .height('100%')
          .accessibilityText('Dual Page Left Canvas')
          .onLoad(() => {
            this.syncBothCanvases();
          })

        XComponent({
          id: 'dualRightCanvas',
          type: 'surface',
          libraryname: 'janus_napi'
        })
          .layoutWeight(1)
          .height('100%')
          .accessibilityText('Dual Page Right Canvas')
          .onLoad(() => {
            this.syncBothCanvases();
          })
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
