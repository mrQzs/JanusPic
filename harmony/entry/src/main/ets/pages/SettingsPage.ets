import { router } from '@kit.ArkUI';
import { AiCatalogStatus, JanusNativeBridge } from '../bridge/JanusNativeBridge';
import { JanusThemeMode, ThemeManager } from '../theme/ThemeManager';

@Entry
@Component
struct SettingsPage {
  @StorageProp('themeMode') themeMode: JanusThemeMode = 'light';
  @State private iccEnabled: boolean = true;
  @State private hdrToneMap: boolean = true;
  @State private renderBackend: 'auto' | 'vulkan' | 'gles3' | 'cpu' = 'auto';
  @State private aiMode: 'auto' | 'nnrt' | 'cpu' = 'auto';
  @State private aiStatus: AiCatalogStatus | null = null;
  @State private statusMessage: string = '';

  aboutToAppear(): void {
    this.aiStatus = JanusNativeBridge.getModelCatalogStatus();
  }

  build() {
    Column({ space: 12 }) {
      Row({ space: 8 }) {
        Button('Back')
          .height(28)
          .accessibilityText('Back to Viewer')
          .onClick(() => router.back())
        Text('Settings')
          .fontSize(15)
          .fontWeight(FontWeight.Bold)
          .fontColor(ThemeManager.instance().palette(this.themeMode).Text)
          .layoutWeight(1)
      }
      .width('100%')

      Row({ space: 8 }) {
        Text('Theme')
          .fontSize(13)
          .fontColor(ThemeManager.instance().palette(this.themeMode).Text)
          .layoutWeight(1)
        Button('Light')
          .height(30)
          .accessibilityText('Switch to Light Theme')
          .onClick(() => ThemeManager.instance().setMode('light'))
        Button('Dark')
          .height(30)
          .accessibilityText('Switch to Dark Theme')
          .onClick(() => ThemeManager.instance().setMode('dark'))
      }

      Row() {
        Text('Monitor ICC Profile')
          .fontSize(13)
          .fontColor(ThemeManager.instance().palette(this.themeMode).Text)
          .layoutWeight(1)
        Toggle({ type: ToggleType.Switch, isOn: this.iccEnabled })
          .accessibilityText('Toggle Monitor ICC Profile')
          .onChange((v: boolean) => {
            this.iccEnabled = v;
            JanusNativeBridge.syncDisplayProfile(this.iccEnabled, this.hdrToneMap);
          })
      }

      Row() {
        Text('HDR Tone Mapping')
          .fontSize(13)
          .fontColor(ThemeManager.instance().palette(this.themeMode).Text)
          .layoutWeight(1)
        Toggle({ type: ToggleType.Switch, isOn: this.hdrToneMap })
          .accessibilityText('Toggle HDR Tone Mapping')
          .onChange((v: boolean) => {
            this.hdrToneMap = v;
            JanusNativeBridge.syncDisplayProfile(this.iccEnabled, this.hdrToneMap);
          })
      }

      Row({ space: 8 }) {
        Text('Canvas Backend')
          .fontSize(13)
          .fontColor(ThemeManager.instance().palette(this.themeMode).Text)
          .layoutWeight(1)
        ForEach(['auto', 'vulkan', 'gles3', 'cpu'], (bk: string) => {
          Button(bk.toUpperCase())
            .height(28)
            .accessibilityText(`Select Canvas Backend ${bk}`)
            .onClick(() => {
              this.renderBackend = bk as 'auto' | 'vulkan' | 'gles3' | 'cpu';
              JanusNativeBridge.setRenderBackend(this.renderBackend);
            })
        })
      }

      Row({ space: 8 }) {
        Text('AI Execution Provider')
          .fontSize(13)
          .fontColor(ThemeManager.instance().palette(this.themeMode).Text)
          .layoutWeight(1)
        ForEach(['auto', 'nnrt', 'cpu'], (ep: string) => {
          Button(ep.toUpperCase())
            .height(28)
            .accessibilityText(`Select AI Execution Provider ${ep}`)
            .onClick(() => {
              this.aiMode = ep as 'auto' | 'nnrt' | 'cpu';
              JanusNativeBridge.setAiExecutionPreference(this.aiMode);
            })
        })
      }

      if (this.aiStatus) {
        Column({ space: 6 }) {
          ForEach(this.aiStatus.models, (m) => {
            Row({ space: 8 }) {
              Text(`${m.name} (${m.available ? 'Verified' : 'Not Installed'})`)
                .fontSize(12)
                .fontColor(ThemeManager.instance().palette(this.themeMode).Text)
                .layoutWeight(1)
              Button('Verify / Install')
                .height(26)
                .fontSize(11)
                .accessibilityText(`Verify and Install Model ${m.id}`)
                .onClick(async () => {
                  try {
                    this.statusMessage = await JanusNativeBridge.verifyAndInstallModel(m.id);
                    this.aiStatus = JanusNativeBridge.getModelCatalogStatus();
                  } catch (e) {
                    this.statusMessage = String(e);
                  }
                })
            }
          })
        }
      }

      Text('HarmonyOS Device Status: static/config verified only (harmony_device_verified: false)')
        .fontSize(11)
        .fontColor(ThemeManager.instance().palette(this.themeMode).TextMuted)

      if (this.statusMessage.length > 0) {
        Text(this.statusMessage)
          .fontSize(11)
          .fontColor(ThemeManager.instance().palette(this.themeMode).TextMuted)
      }
    }
    .width('100%')
    .height('100%')
    .padding(16)
    .backgroundColor(ThemeManager.instance().palette(this.themeMode).Surface)
  }
}
