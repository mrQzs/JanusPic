import { router } from '@kit.ArkUI';
import { fileIo } from '@kit.CoreFileKit';
import { JanusNativeBridge } from '../bridge/JanusNativeBridge';
import { JanusThemeMode, ThemeManager } from '../theme/ThemeManager';

const SUPPORTED_IMAGE_EXTENSIONS: string[] = [
  'png', 'jpg', 'jpeg', 'webp', 'bmp', 'gif', 'tif', 'tiff',
  'heic', 'heif', 'avif', 'jxl', 'psd', 'psb', 'exr', 'tga',
  'dds', 'svg', 'svgz', 'dng', 'cr2', 'nef', 'arw', 'raf'
];

function isSupportedImageName(name: string): boolean {
  const dot = name.lastIndexOf('.');
  if (dot < 0 || dot + 1 >= name.length) {
    return false;
  }
  const ext = name.slice(dot + 1).toLowerCase();
  return SUPPORTED_IMAGE_EXTENSIONS.includes(ext);
}

class BrowserDataSource implements IDataSource {
  private uris: string[] = [];
  private listeners: DataChangeListener[] = [];

  setItems(next: string[]): void {
    this.uris = next;
    for (const listener of this.listeners) {
      listener.onDataReloaded();
    }
  }

  totalCount(): number {
    return this.uris.length;
  }

  getData(index: number): string {
    return this.uris[index] ?? '';
  }

  registerDataChangeListener(listener: DataChangeListener): void {
    if (this.listeners.indexOf(listener) < 0) {
      this.listeners.push(listener);
    }
  }

  unregisterDataChangeListener(listener: DataChangeListener): void {
    const idx = this.listeners.indexOf(listener);
    if (idx >= 0) {
      this.listeners.splice(idx, 1);
    }
  }
}

@Entry
@Component
struct BrowserPage {
  @StorageProp('themeMode') themeMode: JanusThemeMode = 'light';
  @State private selectedFolder: string = '';
  @State private selectedUri: string = '';
  private dataSource: BrowserDataSource = new BrowserDataSource();

  private async loadFolderImages(folderUri: string): Promise<void> {
    this.selectedUri = '';
    let entries = await JanusNativeBridge.listDirectory(folderUri);
    if (entries.length === 0) {
      try {
        const rawDirPath = folderUri.startsWith('file://')
          ? folderUri.replace(/^file:\/\/[^/]*/, '')
          : folderUri;
        const names = fileIo.listFileSync(rawDirPath);
        const sep = rawDirPath.endsWith('/') ? '' : '/';
        const filtered: string[] = [];
        for (const name of names) {
          if (isSupportedImageName(name)) {
            filtered.push(`${rawDirPath}${sep}${name}`);
          }
        }
        filtered.sort();
        entries = filtered;
      } catch {
        entries = [];
      }
    }
    this.dataSource.setItems(entries);
  }

  private async pickFolder(): Promise<void> {
    const folders = await JanusNativeBridge.pickAndPersistFolder();
    if (folders.length > 0) {
      this.selectedFolder = folders[0];
      await this.loadFolderImages(folders[0]);
    }
  }

  build() {
    Column() {
      Row({ space: 8 }) {
        Button('Back')
          .height(28)
          .accessibilityText('Back to Viewer')
          .onClick(() => router.back())
        Text(this.selectedFolder.length > 0 ? this.selectedFolder : 'Library Browser')
          .fontSize(13)
          .fontColor(ThemeManager.instance().palette(this.themeMode).Text)
          .layoutWeight(1)
        Button('Select Folder')
          .height(28)
          .accessibilityText('Select Folder with DocumentViewPicker')
          .onClick(() => this.pickFolder())
      }
      .width('100%')
      .height(42)
      .padding({ left: 12, right: 12 })
      .backgroundColor(ThemeManager.instance().palette(this.themeMode).SurfaceRaised)
      .border({ width: { bottom: 1 }, color: ThemeManager.instance().palette(this.themeMode).Hairline })

      Row() {
        Column({ space: 8 }) {
          Button('All Images')
            .width('100%')
            .accessibilityText('Show All Images')
            .onClick(async () => {
              if (this.selectedFolder.length > 0) {
                await this.loadFolderImages(this.selectedFolder);
              } else {
                await this.pickFolder();
              }
            })
          Button('Open Selected')
            .width('100%')
            .enabled(this.selectedUri.length > 0)
            .accessibilityText('Open Selected Image in Viewer')
            .onClick(async () => {
              await JanusNativeBridge.openFile(this.selectedUri);
              router.back();
            })
        }
        .width(200)
        .height('100%')
        .padding(10)
        .backgroundColor(ThemeManager.instance().palette(this.themeMode).SurfaceSunken)

        WaterFlow() {
          LazyForEach(this.dataSource, (uri: string) => {
            FlowItem() {
              Column({ space: 4 }) {
                Image(uri.startsWith('/') ? `file://${uri}` : uri)
                  .width('100%')
                  .height(140)
                  .objectFit(ImageFit.Cover)
                  .borderRadius(6)
                Text(uri)
                  .fontSize(11)
                  .maxLines(1)
                  .textOverflow({ overflow: TextOverflow.Ellipsis })
                  .fontColor(ThemeManager.instance().palette(this.themeMode).Text)
              }
              .padding(6)
              .borderRadius(8)
              .backgroundColor(
                this.selectedUri === uri
                  ? ThemeManager.instance().palette(this.themeMode).AccentCyanSoft
                  : ThemeManager.instance().palette(this.themeMode).SurfaceRaised
              )
              .accessibilityText(`Library Item ${uri}`)
              .onClick(() => { this.selectedUri = uri; })
            }
          }, (uri: string) => uri)
        }
        .columnsTemplate('1fr 1fr 1fr 1fr')
        .columnsGap(8)
        .rowsGap(8)
        .padding(12)
        .layoutWeight(1)
        .height('100%')
      }
      .layoutWeight(1)
      .width('100%')
    }
    .width('100%')
    .height('100%')
    .backgroundColor(ThemeManager.instance().palette(this.themeMode).Surface)
  }
}
