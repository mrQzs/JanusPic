import janusNapi from 'libjanus_napi.so';
import { picker, fileShare } from '@kit.CoreFileKit';
import { display } from '@kit.ArkUI';

export interface DocumentSnapshot {
  isOpen: boolean;
  path: string;
  width: number;
  height: number;
  currentPage: number;
  pageCount: number;
  isDownscaled: boolean;
  isHdr: boolean;
  stateRevision: number;
  colorBadgeText: string;
  canUndo: boolean;
  canRedo: boolean;
  isModified: boolean;
  editorRevision: number;
}

export interface ParamEnumOption {
  value: string;
  labelTrId?: string;
}

export interface ParamVisibleWhen {
  key: string;
  equals?: Object;
}

export interface ParamControlSpec {
  key: string;
  type: 'slider' | 'toggle' | 'enum' | 'color' | 'cropRect' | 'point2d' | 'file';
  min?: number;
  max?: number;
  step?: number;
  default?: Object;
  labelTrId?: string;
  groupTrId?: string;
  visibleWhen?: ParamVisibleWhen;
  options?: ParamEnumOption[];
}

export interface PluginParamSchema {
  schemaVersion: number;
  toolId: string;
  supportsLivePreview: boolean;
  controls: ParamControlSpec[];
}

export interface AiCatalogModel {
  id: string;
  name: string;
  license: string;
  sha256: string;
  available: boolean;
  message: string;
  bytes: number;
}

export interface AiCatalogStatus {
  models: AiCatalogModel[];
  preference: string;
  activeExecutionProvider: string;
  cpuFallbackEnabled: boolean;
  harmonyDeviceVerified: boolean;
}

const DEFAULT_SNAPSHOT: DocumentSnapshot = {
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

export class JanusNativeBridge {
  private static initialized: boolean = false;
  private static eventsSubscribed: boolean = false;
  private static eventListeners: Array<(topic: string, payload: string) => void> = [];

  static init(filesDir: string, cacheDir: string): boolean {
    if (!JanusNativeBridge.initialized) {
      JanusNativeBridge.initialized = janusNapi.initCore(filesDir, cacheDir);
      if (JanusNativeBridge.initialized && JanusNativeBridge.eventListeners.length > 0 && !JanusNativeBridge.eventsSubscribed) {
        JanusNativeBridge.subscribeNativeEvents();
      }
    }
    return JanusNativeBridge.initialized;
  }

  static dispose(): void {
    if (JanusNativeBridge.initialized) {
      janusNapi.dispose();
      JanusNativeBridge.initialized = false;
      JanusNativeBridge.eventsSubscribed = false;
    }
  }

  private static subscribeNativeEvents(): void {
    JanusNativeBridge.eventsSubscribed = true;
    janusNapi.subscribeEvents((topic: string, payload: string) => {
      for (const listener of JanusNativeBridge.eventListeners) {
        listener(topic, payload);
      }
    });
  }

  static addEventListener(listener: (topic: string, payload: string) => void): void {
    if (JanusNativeBridge.eventListeners.indexOf(listener) < 0) {
      JanusNativeBridge.eventListeners.push(listener);
    }
    if (JanusNativeBridge.initialized && !JanusNativeBridge.eventsSubscribed) {
      JanusNativeBridge.subscribeNativeEvents();
    }
  }

  static removeEventListener(listener: (topic: string, payload: string) => void): void {
    const idx = JanusNativeBridge.eventListeners.indexOf(listener);
    if (idx >= 0) {
      JanusNativeBridge.eventListeners.splice(idx, 1);
    }
  }

  static parseSnapshot(raw: string): DocumentSnapshot {
    try {
      return JSON.parse(raw) as DocumentSnapshot;
    } catch {
      return DEFAULT_SNAPSHOT;
    }
  }

  static async openFile(uriOrPath: string): Promise<DocumentSnapshot> {
    const raw = await janusNapi.openFile(uriOrPath);
    const snap = JanusNativeBridge.parseSnapshot(raw);
    AppStorage.setOrCreate('docState', snap);
    return snap;
  }

  static async closeDocument(): Promise<DocumentSnapshot> {
    const raw = await janusNapi.closeDocument();
    const snap = JanusNativeBridge.parseSnapshot(raw);
    AppStorage.setOrCreate('docState', snap);
    return snap;
  }

  static async navigateNext(): Promise<DocumentSnapshot> {
    const raw = await janusNapi.navigateNext();
    const snap = JanusNativeBridge.parseSnapshot(raw);
    AppStorage.setOrCreate('docState', snap);
    return snap;
  }

  static async navigatePrevious(): Promise<DocumentSnapshot> {
    const raw = await janusNapi.navigatePrevious();
    const snap = JanusNativeBridge.parseSnapshot(raw);
    AppStorage.setOrCreate('docState', snap);
    return snap;
  }

  static async setCurrentPage(page: number): Promise<DocumentSnapshot> {
    const raw = await janusNapi.setCurrentPage(page);
    const snap = JanusNativeBridge.parseSnapshot(raw);
    AppStorage.setOrCreate('docState', snap);
    return snap;
  }

  static getState(): DocumentSnapshot {
    return JanusNativeBridge.parseSnapshot(janusNapi.getState());
  }

  static async undo(): Promise<DocumentSnapshot> {
    const raw = await janusNapi.undo();
    const snap = JanusNativeBridge.parseSnapshot(raw);
    AppStorage.setOrCreate('docState', snap);
    return snap;
  }

  static async redo(): Promise<DocumentSnapshot> {
    const raw = await janusNapi.redo();
    const snap = JanusNativeBridge.parseSnapshot(raw);
    AppStorage.setOrCreate('docState', snap);
    return snap;
  }

  static viewportUpdateTransform(
    zoom: number,
    panX: number,
    panY: number,
    dpr: number,
    fitToWindow: boolean,
    surfaceId: string = 'janusCanvas',
    pageOffset: number = 0
  ): void {
    janusNapi.viewportUpdateTransform(zoom, panX, panY, dpr, fitToWindow, surfaceId, pageOffset);
  }

  static requestRender(surfaceId: string = 'janusCanvas'): void {
    janusNapi.requestRender(surfaceId);
  }

  static setRenderBackend(backend: 'auto' | 'vulkan' | 'gles3' | 'cpu'): void {
    janusNapi.setRenderBackend(backend);
  }

  static getRenderBackend(surfaceId: string = 'janusCanvas'): string {
    return janusNapi.getRenderBackend(surfaceId);
  }

  static listPluginTools(): string[] {
    try {
      return JSON.parse(janusNapi.listPluginTools()) as string[];
    } catch {
      return [];
    }
  }

  static getToolSchema(toolId: string): PluginParamSchema | null {
    try {
      const raw = janusNapi.getToolSchema(toolId);
      if (!raw || raw.length === 0) {
        return null;
      }
      return JSON.parse(raw) as PluginParamSchema;
    } catch {
      return null;
    }
  }

  static async applyTool(
    toolId: string,
    params: Record<string, Object>,
    expectedRevision: number
  ): Promise<DocumentSnapshot> {
    const raw = await janusNapi.applyTool(toolId, JSON.stringify(params), expectedRevision);
    const snap = JanusNativeBridge.parseSnapshot(raw);
    AppStorage.setOrCreate('docState', snap);
    return snap;
  }

  static async listDirectory(uriOrPath: string): Promise<string[]> {
    try {
      const raw = await janusNapi.listDirectory(uriOrPath);
      const parsed = JSON.parse(raw) as string[];
      return Array.isArray(parsed) ? parsed : [];
    } catch {
      return [];
    }
  }

  static async extractPalette(uriOrPath: string, count: number = 6): Promise<string> {
    return janusNapi.extractPalette(uriOrPath, count);
  }

  static async decodeQrCode(uriOrPath: string): Promise<string> {
    return janusNapi.decodeQrCode(uriOrPath);
  }

  static getModelCatalogStatus(): AiCatalogStatus | null {
    try {
      return JSON.parse(janusNapi.getModelCatalogStatus()) as AiCatalogStatus;
    } catch {
      return null;
    }
  }

  static async verifyAndInstallModel(
    modelId: string,
    onProgress?: (phase: number, done: number, total: number) => void
  ): Promise<string> {
    return janusNapi.verifyAndInstallModel(modelId, onProgress);
  }

  static setAiExecutionPreference(mode: 'auto' | 'nnrt' | 'cpu'): boolean {
    return janusNapi.setAiExecutionPreference(mode);
  }

  static syncDisplayProfile(iccEnabled: boolean = true, hdrToneMap: boolean = true): void {
    try {
      const disp = display.getDefaultDisplaySync();
      const spaces = disp.supportedColorSpaces ?? [];
      let token = 'SRGB';
      if (spaces.some((s) => String(s).toUpperCase().includes('BT2020'))) {
        token = 'BT2020';
      } else if (spaces.some((s) => String(s).toUpperCase().includes('P3'))) {
        token = 'DISPLAY_P3';
      } else if (spaces.some((s) => String(s).toUpperCase().includes('ADOBE'))) {
        token = 'ADOBE_RGB';
      }
      janusNapi.setDisplayProfile(String(disp.id), token, iccEnabled, hdrToneMap);
    } catch {
      janusNapi.setDisplayProfile('0', 'SRGB', iccEnabled, hdrToneMap);
    }
  }

  static async pickAndPersistImages(): Promise<string[]> {
    const photoPicker = new picker.PhotoViewPicker();
    const opts = new picker.PhotoSelectOptions();
    opts.MIMEType = picker.PhotoViewMIMETypes.IMAGE_TYPE;
    opts.maxSelectNumber = 1;
    const result = await photoPicker.select(opts);
    const uris = result.photoUris ?? [];
    await JanusNativeBridge.persistReadPermissions(uris);
    return uris;
  }

  static async pickAndPersistFolder(): Promise<string[]> {
    const docPicker = new picker.DocumentViewPicker();
    const opts = new picker.DocumentSelectOptions();
    opts.selectMode = picker.DocumentSelectMode.FOLDER;
    const uris = await docPicker.select(opts);
    await JanusNativeBridge.persistReadPermissions(uris);
    return uris;
  }

  static async pickSingleFileUri(): Promise<string> {
    const docPicker = new picker.DocumentViewPicker();
    const opts = new picker.DocumentSelectOptions();
    opts.maxSelectNumber = 1;
    const uris = await docPicker.select(opts);
    await JanusNativeBridge.persistReadPermissions(uris);
    return uris.length > 0 ? uris[0] : '';
  }

  private static async persistReadPermissions(uris: string[]): Promise<void> {
    if (!uris || uris.length === 0) {
      return;
    }
    try {
      const policies: fileShare.PolicyInfo[] = uris.map((uri) => ({
        uri,
        operationMode: fileShare.OperationMode.READ_MODE,
      }));
      await fileShare.persistPermission(policies);
    } catch {
      // Permission persistence may be unavailable on non-authorized mock sessions.
    }
  }
}
