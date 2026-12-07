import {
  JanusNativeBridge,
  ParamControlSpec,
  PluginParamSchema
} from '../bridge/JanusNativeBridge';
import { JanusThemeMode, ThemeManager } from '../theme/ThemeManager';

interface CropRectParam {
  x: number;
  y: number;
  w: number;
  h: number;
}

interface Point2dParam {
  x: number;
  y: number;
}

@Component
export struct PluginParamSheet {
  @StorageProp('themeMode') themeMode: JanusThemeMode = 'light';
  @Prop toolId: string = 'color-adjust';
  @Prop stateRevision: number = 0;
  @State private availableTools: string[] = [];
  @State private schema: PluginParamSchema | null = null;
  @State private values: Record<string, Object> = {};
  @State private livePreview: boolean = true;
  @State private busy: boolean = false;
  private previewApplied: boolean = false;
  private previewDirty: boolean = false;
  private previewInFlight: boolean = false;
  private previewRescheduled: boolean = false;
  private disposed: boolean = false;

  onPreviewTool?: (toolId: string, params: Record<string, Object>, rev: number) => Promise<void>;
  onApplied: () => void = () => {};
  onClose: () => void = () => {};

  aboutToAppear(): void {
    this.disposed = false;
    this.availableTools = JanusNativeBridge.listPluginTools();
    this.loadSchemaSync(this.toolId);
  }

  aboutToDisappear(): void {
    this.disposed = true;
    this.previewRescheduled = false;
    if (this.previewApplied) {
      void this.revertPreview();
    }
  }

  private loadSchemaSync(id: string): void {
    this.toolId = id;
    const loaded = JanusNativeBridge.getToolSchema(id);
    this.schema = loaded;
    const nextVals: Record<string, Object> = {};
    if (loaded) {
      for (const ctrl of loaded.controls) {
        if (ctrl.default !== undefined) {
          nextVals[ctrl.key] = ctrl.default;
        }
      }
    }
    this.values = nextVals;
    this.previewApplied = false;
    this.previewDirty = false;
  }

  private async switchTool(id: string): Promise<void> {
    if (this.busy) {
      return;
    }
    await this.revertPreview();
    this.loadSchemaSync(id);
  }

  private isControlVisible(ctrl: ParamControlSpec): boolean {
    if (!ctrl.visibleWhen) {
      return true;
    }
    const cur = this.values[ctrl.visibleWhen.key];
    return JSON.stringify(cur) === JSON.stringify(ctrl.visibleWhen.equals);
  }

  private setParam(key: string, val: Object): void {
    const copy: Record<string, Object> = {};
    const keys = Object.keys(this.values);
    for (const k of keys) {
      copy[k] = this.values[k];
    }
    copy[key] = val;
    this.values = copy;
    this.previewDirty = true;
    if (this.livePreview && this.schema?.supportsLivePreview) {
      this.triggerLivePreview();
    }
  }

  private async revertPreview(): Promise<void> {
    if (!this.previewApplied) {
      return;
    }
    try {
      await JanusNativeBridge.undo();
      this.previewApplied = false;
      this.onApplied();
    } catch {
      this.previewApplied = false;
    }
  }

  private triggerLivePreview(): void {
    if (!this.schema || !this.schema.supportsLivePreview || !this.livePreview || this.busy) {
      return;
    }
    if (this.previewInFlight) {
      this.previewRescheduled = true;
      return;
    }
    this.runPreviewPass();
  }

  private async runPreviewPass(): Promise<void> {
    this.previewInFlight = true;
    try {
      do {
        this.previewRescheduled = false;
        if (!this.livePreview || !this.schema?.supportsLivePreview) {
          break;
        }
        if (this.previewApplied) {
          await JanusNativeBridge.undo();
          this.previewApplied = false;
        }
        const snap = JanusNativeBridge.getState();
        if (!snap.isOpen) {
          break;
        }
        const paramsSnapshot = this.values;
        if (this.onPreviewTool) {
          await this.onPreviewTool(this.toolId, paramsSnapshot, snap.stateRevision);
        } else {
          await JanusNativeBridge.applyTool(this.toolId, paramsSnapshot, snap.stateRevision);
          this.onApplied();
        }
        this.previewApplied = true;
        this.previewDirty = false;
        if (this.disposed) {
          await this.revertPreview();
          break;
        }
      } while (this.previewRescheduled && this.livePreview && !this.disposed);
    } catch {
      // Ignore transient revision mismatches during rapid live-preview updates.
    } finally {
      this.previewInFlight = false;
    }
  }

  private numberValue(key: string, fallback: number): number {
    const v = this.values[key];
    return typeof v === 'number' ? v : fallback;
  }

  private boolValue(key: string, fallback: boolean): boolean {
    const v = this.values[key];
    return typeof v === 'boolean' ? v : fallback;
  }

  private stringValue(key: string, fallback: string): string {
    const v = this.values[key];
    return typeof v === 'string' ? v : fallback;
  }

  private rectValue(key: string): CropRectParam {
    const v = this.values[key] as CropRectParam | undefined;
    if (v && typeof v.x === 'number') {
      return v;
    }
    return { x: 0, y: 0, w: 0, h: 0 };
  }

  private pointValue(key: string): Point2dParam {
    const v = this.values[key] as Point2dParam | undefined;
    if (v && typeof v.x === 'number') {
      return v;
    }
    return { x: 0, y: 0 };
  }

  private async commitApply(): Promise<void> {
    if (!this.schema || this.busy) {
      return;
    }
    this.busy = true;
    try {
      if (this.previewApplied && !this.previewDirty) {
        this.previewApplied = false;
        this.onApplied();
        return;
      }
      if (this.previewApplied) {
        await JanusNativeBridge.undo();
        this.previewApplied = false;
      }
      const rev = JanusNativeBridge.getState().stateRevision || this.stateRevision;
      await JanusNativeBridge.applyTool(this.toolId, this.values, rev);
      this.previewDirty = false;
      this.onApplied();
    } finally {
      this.busy = false;
    }
  }

  private async closeSheet(): Promise<void> {
    await this.revertPreview();
    this.onClose();
  }

  @Builder
  private renderControl(ctrl: ParamControlSpec) {
    Column({ space: 6 }) {
      Text(ctrl.labelTrId ?? ctrl.key)
        .fontSize(12)
        .fontWeight(FontWeight.Medium)
        .fontColor(ThemeManager.instance().palette(this.themeMode).Text)

      if (ctrl.type === 'slider') {
        Row({ space: 8 }) {
          Slider({
            value: this.numberValue(ctrl.key, ctrl.min ?? 0),
            min: ctrl.min ?? 0,
            max: ctrl.max ?? 100,
            step: ctrl.step ?? 1
          })
            .layoutWeight(1)
            .accessibilityText(`Slider ${ctrl.key}`)
            .onChange((v: number) => {
              this.setParam(ctrl.key, v);
            })
          Text(this.numberValue(ctrl.key, ctrl.min ?? 0).toFixed(2))
            .fontSize(11)
            .fontColor(ThemeManager.instance().palette(this.themeMode).TextMuted)
        }
      } else if (ctrl.type === 'toggle') {
        Toggle({ type: ToggleType.Switch, isOn: this.boolValue(ctrl.key, false) })
          .accessibilityText(`Toggle ${ctrl.key}`)
          .onChange((isOn: boolean) => this.setParam(ctrl.key, isOn))
      } else if (ctrl.type === 'enum') {
        Flex({ wrap: FlexWrap.Wrap, direction: FlexDirection.Row }) {
          ForEach(ctrl.options ?? [], (opt) => {
            Button(opt.labelTrId ?? opt.value)
              .height(28)
              .margin({ right: 6, bottom: 6 })
              .fontSize(11)
              .backgroundColor(
                this.stringValue(ctrl.key, '') === opt.value
                  ? ThemeManager.instance().palette(this.themeMode).AccentCyanSoft
                  : ThemeManager.instance().palette(this.themeMode).SurfaceSunken
              )
              .fontColor(ThemeManager.instance().palette(this.themeMode).Text)
              .accessibilityText(`Select ${ctrl.key} ${opt.value}`)
              .onClick(() => this.setParam(ctrl.key, opt.value))
          })
        }
      } else if (ctrl.type === 'color') {
        Row({ space: 6 }) {
          ForEach(['#FFFFFF', '#000000', '#52E4FC', '#B60651', '#1F7A47'], (swatch: string) => {
            Button('')
              .width(24)
              .height(24)
              .borderRadius(6)
              .backgroundColor(swatch)
              .border({
                width: this.stringValue(ctrl.key, '') === swatch ? 2 : 1,
                color: ThemeManager.instance().palette(this.themeMode).HairlineStrong
              })
              .accessibilityText(`Color ${ctrl.key} ${swatch}`)
              .onClick(() => this.setParam(ctrl.key, swatch))
          })
        }
      } else if (ctrl.type === 'cropRect') {
        Row({ space: 6 }) {
          TextInput({ text: String(this.rectValue(ctrl.key).x), placeholder: 'x' })
            .layoutWeight(1)
            .type(InputType.Number)
            .accessibilityText(`${ctrl.key} X`)
            .onChange((v: string) => {
              const r = this.rectValue(ctrl.key);
              this.setParam(ctrl.key, { x: Number(v) || 0, y: r.y, w: r.w, h: r.h });
            })
          TextInput({ text: String(this.rectValue(ctrl.key).y), placeholder: 'y' })
            .layoutWeight(1)
            .type(InputType.Number)
            .accessibilityText(`${ctrl.key} Y`)
            .onChange((v: string) => {
              const r = this.rectValue(ctrl.key);
              this.setParam(ctrl.key, { x: r.x, y: Number(v) || 0, w: r.w, h: r.h });
            })
          TextInput({ text: String(this.rectValue(ctrl.key).w), placeholder: 'w' })
            .layoutWeight(1)
            .type(InputType.Number)
            .accessibilityText(`${ctrl.key} Width`)
            .onChange((v: string) => {
              const r = this.rectValue(ctrl.key);
              this.setParam(ctrl.key, { x: r.x, y: r.y, w: Math.max(0, Number(v) || 0), h: r.h });
            })
          TextInput({ text: String(this.rectValue(ctrl.key).h), placeholder: 'h' })
            .layoutWeight(1)
            .type(InputType.Number)
            .accessibilityText(`${ctrl.key} Height`)
            .onChange((v: string) => {
              const r = this.rectValue(ctrl.key);
              this.setParam(ctrl.key, { x: r.x, y: r.y, w: r.w, h: Math.max(0, Number(v) || 0) });
            })
        }
      } else if (ctrl.type === 'point2d') {
        Row({ space: 6 }) {
          TextInput({ text: String(this.pointValue(ctrl.key).x), placeholder: 'x' })
            .layoutWeight(1)
            .type(InputType.Number)
            .accessibilityText(`${ctrl.key} Point X`)
            .onChange((v: string) => {
              const pt = this.pointValue(ctrl.key);
              this.setParam(ctrl.key, { x: Number(v) || 0, y: pt.y });
            })
          TextInput({ text: String(this.pointValue(ctrl.key).y), placeholder: 'y' })
            .layoutWeight(1)
            .type(InputType.Number)
            .accessibilityText(`${ctrl.key} Point Y`)
            .onChange((v: string) => {
              const pt = this.pointValue(ctrl.key);
              this.setParam(ctrl.key, { x: pt.x, y: Number(v) || 0 });
            })
        }
      } else if (ctrl.type === 'file') {
        Row({ space: 8 }) {
          Text(this.stringValue(ctrl.key, 'None'))
            .layoutWeight(1)
            .fontSize(11)
            .maxLines(1)
            .textOverflow({ overflow: TextOverflow.Ellipsis })
            .fontColor(ThemeManager.instance().palette(this.themeMode).TextMuted)
          Button('Browse')
            .height(28)
            .fontSize(11)
            .accessibilityText(`Choose File for ${ctrl.key}`)
            .onClick(async () => {
              const picked = await JanusNativeBridge.pickSingleFileUri();
              if (picked.length > 0) {
                this.setParam(ctrl.key, picked);
              }
            })
        }
      }
    }
    .width('100%')
    .padding(8)
    .borderRadius(6)
    .backgroundColor(ThemeManager.instance().palette(this.themeMode).SurfaceRaised)
    .border({ width: 1, color: ThemeManager.instance().palette(this.themeMode).Hairline })
  }

  build() {
    Column({ space: 12 }) {
      Row() {
        Text('Edit Parameters')
          .fontSize(14)
          .fontWeight(FontWeight.Bold)
          .fontColor(ThemeManager.instance().palette(this.themeMode).Text)
          .layoutWeight(1)
        Button('Close')
          .height(28)
          .fontSize(12)
          .accessibilityText('Close Parameter Sheet')
          .onClick(() => this.closeSheet())
      }
      .width('100%')

      Flex({ wrap: FlexWrap.Wrap, direction: FlexDirection.Row }) {
        ForEach(this.availableTools, (tid: string) => {
          Button(tid)
            .height(26)
            .margin({ right: 6, bottom: 6 })
            .fontSize(11)
            .backgroundColor(
              this.toolId === tid
                ? ThemeManager.instance().palette(this.themeMode).AccentCyan
                : ThemeManager.instance().palette(this.themeMode).SurfaceSunken
            )
            .fontColor(
              this.toolId === tid
                ? ThemeManager.instance().palette(this.themeMode).TextOnAccent
                : ThemeManager.instance().palette(this.themeMode).Text
            )
            .accessibilityText(`Select Tool ${tid}`)
            .onClick(() => this.switchTool(tid))
        })
      }

      Row() {
        Text('Live Preview')
          .fontSize(12)
          .fontColor(ThemeManager.instance().palette(this.themeMode).Text)
          .layoutWeight(1)
        Toggle({ type: ToggleType.Switch, isOn: this.livePreview })
          .accessibilityText('Toggle Live Preview')
          .onChange((v: boolean) => {
            this.livePreview = v;
            if (v) {
              this.triggerLivePreview();
            } else {
              this.revertPreview();
            }
          })
      }

      Scroll() {
        Column({ space: 8 }) {
          if (this.schema) {
            ForEach(this.schema.controls, (ctrl: ParamControlSpec) => {
              if (this.isControlVisible(ctrl)) {
                this.renderControl(ctrl)
              }
            })
          }
        }
        .width('100%')
      }
      .layoutWeight(1)

      Button(this.busy ? 'Applying...' : 'Apply')
        .width('100%')
        .height(36)
        .enabled(!this.busy)
        .backgroundColor(ThemeManager.instance().palette(this.themeMode).AccentCyan)
        .fontColor(ThemeManager.instance().palette(this.themeMode).TextOnAccent)
        .accessibilityText('Apply Tool Parameters')
        .onClick(() => this.commitApply())
    }
    .width(320)
    .height('100%')
    .padding(12)
    .backgroundColor(ThemeManager.instance().palette(this.themeMode).Surface)
    .border({
      width: { left: 1 },
      color: ThemeManager.instance().palette(this.themeMode).HairlineStrong
    })
  }
}
