import { JanusThemeMode, ThemeManager } from '../theme/ThemeManager';

@Component
export struct MetalBar {
  @StorageProp('themeMode') themeMode: JanusThemeMode = 'light';
  @Prop title: string = 'JanusPic';
  @Prop canUndo: boolean = false;
  @Prop canRedo: boolean = false;
  onOpenFile: () => void = () => {};
  onOpenBrowser: () => void = () => {};
  onOpenDual: () => void = () => {};
  onOpenCompare: () => void = () => {};
  onOpenTools: () => void = () => {};
  onUndo: () => void = () => {};
  onRedo: () => void = () => {};
  onOpenSettings: () => void = () => {};

  build() {
    Row({ space: 8 }) {
      Image($r('app.media.app_icon'))
        .width(22)
        .height(22)
        .borderRadius(11)
        .accessibilityText('JanusPic Logo')

      Text(this.title)
        .fontSize(13)
        .fontWeight(FontWeight.Medium)
        .fontColor(ThemeManager.instance().titleMetal(this.themeMode).ink)
        .maxLines(1)
        .textOverflow({ overflow: TextOverflow.Ellipsis })
        .layoutWeight(1)

      Button('Open')
        .height(28)
        .fontSize(12)
        .fontColor(ThemeManager.instance().titleMetal(this.themeMode).ink)
        .backgroundColor(Color.Transparent)
        .accessibilityText('Open Image')
        .onClick(() => this.onOpenFile())

      Button('Browser')
        .height(28)
        .fontSize(12)
        .fontColor(ThemeManager.instance().titleMetal(this.themeMode).ink)
        .backgroundColor(Color.Transparent)
        .accessibilityText('Open Library Browser')
        .onClick(() => this.onOpenBrowser())

      Button('Dual')
        .height(28)
        .fontSize(12)
        .fontColor(ThemeManager.instance().titleMetal(this.themeMode).ink)
        .backgroundColor(Color.Transparent)
        .accessibilityText('Open Dual Page Reader')
        .onClick(() => this.onOpenDual())

      Button('Compare')
        .height(28)
        .fontSize(12)
        .fontColor(ThemeManager.instance().titleMetal(this.themeMode).ink)
        .backgroundColor(Color.Transparent)
        .accessibilityText('Open Image Compare')
        .onClick(() => this.onOpenCompare())

      Button('Edit')
        .height(28)
        .fontSize(12)
        .fontColor(ThemeManager.instance().titleMetal(this.themeMode).ink)
        .backgroundColor(Color.Transparent)
        .accessibilityText('Toggle Plugin Parameter Sheet')
        .onClick(() => this.onOpenTools())

      Button('Undo')
        .height(28)
        .fontSize(12)
        .enabled(this.canUndo)
        .fontColor(ThemeManager.instance().titleMetal(this.themeMode).ink)
        .backgroundColor(Color.Transparent)
        .accessibilityText('Undo Last Edit')
        .onClick(() => this.onUndo())

      Button('Redo')
        .height(28)
        .fontSize(12)
        .enabled(this.canRedo)
        .fontColor(ThemeManager.instance().titleMetal(this.themeMode).ink)
        .backgroundColor(Color.Transparent)
        .accessibilityText('Redo Edit')
        .onClick(() => this.onRedo())

      Button('Settings')
        .height(28)
        .fontSize(12)
        .fontColor(ThemeManager.instance().titleMetal(this.themeMode).ink)
        .backgroundColor(Color.Transparent)
        .accessibilityText('Open Settings')
        .onClick(() => this.onOpenSettings())
    }
    .width('100%')
    .height(40)
    .padding({ left: 12, right: 12 })
    .linearGradient({
      direction: GradientDirection.Right,
      colors: ThemeManager.instance().titleMetal(this.themeMode).bands.map(
        (b): [ResourceColor, number] => [b.hex, b.pos]
      )
    })
    .border({
      width: { bottom: 1 },
      color: ThemeManager.instance().titleMetal(this.themeMode).edge
    })
  }
}
