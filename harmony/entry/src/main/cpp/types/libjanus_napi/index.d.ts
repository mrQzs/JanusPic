export const initCore: (filesDir: string, cacheDir: string) => boolean;
export const dispose: () => void;
export const openFile: (uriOrPath: string) => Promise<string>;
export const closeDocument: () => Promise<string>;
export const setCurrentPage: (page: number) => Promise<string>;
export const navigateSeed: (uriOrPath: string) => Promise<string>;
export const navigateNext: () => Promise<string>;
export const navigatePrevious: () => Promise<string>;
export const getState: () => string;
export const setDisplayProfile: (
  screenId: string,
  platformToken: string,
  iccEnabled: boolean,
  hdrToneMap: boolean
) => boolean;
export const undo: () => Promise<string>;
export const redo: () => Promise<string>;
export const triggerCommand: (commandId: string) => Promise<string>;
export const listCommands: () => string;
export const listDirectory: (uriOrPath: string) => Promise<string>;
export const subscribeEvents: (callback: ((topic: string, jsonPayload: string) => void) | null) => void;

export const viewportUpdateTransform: (
  zoom: number,
  panX: number,
  panY: number,
  dpr: number,
  fitToWindow: boolean,
  surfaceId?: string,
  pageOffset?: number
) => void;
export const requestRender: (surfaceId?: string) => void;
export const setRenderBackend: (backend: 'auto' | 'vulkan' | 'gles3' | 'cpu') => void;
export const getRenderBackend: (surfaceId?: string) => string;

export const listPluginTools: () => string;
export const getToolSchema: (toolId: string) => string;
export const applyTool: (toolId: string, paramsJson: string, expectedRevision: number) => Promise<string>;
export const extractPalette: (uriOrPath: string, count: number) => Promise<string>;
export const decodeQrCode: (uriOrPath: string) => Promise<string>;

export const getModelCatalogStatus: () => string;
export const verifyAndInstallModel: (
  modelId: string,
  onProgress?: (phase: number, done: number, total: number) => void
) => Promise<string>;
export const setAiExecutionPreference: (mode: 'auto' | 'nnrt' | 'cpu') => boolean;
export const runSuperResolution: (srcPath: string, dstPath: string, scale: number) => Promise<string>;
export const runInpainting: (srcPath: string, maskPath: string, dstPath: string) => Promise<string>;
export const runOcr: (srcPath: string, languageTag: string) => Promise<string>;
export const cancelAiTask: () => void;
