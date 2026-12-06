import { common } from '@kit.AbilityKit';
import { util } from '@kit.ArkTS';

export type JanusThemeMode = 'light' | 'dark';

export interface ThemePalette {
  Stage: string;
  StageEdge: string;
  Surface: string;
  SurfaceRaised: string;
  SurfaceSunken: string;
  SurfaceHover: string;
  SurfaceActive: string;
  Hairline: string;
  HairlineStrong: string;
  Text: string;
  TextMuted: string;
  TextFaint: string;
  TextOnAccent: string;
  AccentCyan: string;
  AccentCyanHover: string;
  AccentCyanPress: string;
  AccentCyanSoft: string;
  AccentCyanLine: string;
  Success: string;
  Warning: string;
  Danger: string;
}

export interface MetalStop {
  pos: number;
  hex: string;
}

export interface MetalSpec {
  bands: MetalStop[];
  ink: string;
  ink2: string;
  edge: string;
}

interface RawMetalColor {
  hex: string;
}

interface RawMetalData {
  bands: MetalStop[];
  ink: RawMetalColor;
  ink2: RawMetalColor;
}

interface RawMetalGroup {
  cyan?: RawMetalData;
  crimson?: RawMetalData;
}

interface RawThemeTokensJson {
  light: ThemePalette;
  dark: ThemePalette;
  metal?: RawMetalGroup;
}

const FALLBACK_LIGHT: ThemePalette = {
  Stage: '#E6E6E6',
  StageEdge: '#DADADC',
  Surface: '#FFFFFF',
  SurfaceRaised: '#FFFFFF',
  SurfaceSunken: '#F5F5F6',
  SurfaceHover: '#F0F0F2',
  SurfaceActive: '#E4E4E8',
  Hairline: '#E2E2E6',
  HairlineStrong: '#C9CAD0',
  Text: '#121722',
  TextMuted: '#4B5161',
  TextFaint: '#626876',
  TextOnAccent: '#06222B',
  AccentCyan: '#52E4FC',
  AccentCyanHover: '#3CD9F5',
  AccentCyanPress: '#1FC6E9',
  AccentCyanSoft: '#DDF7FC',
  AccentCyanLine: '#0089C7',
  Success: '#1F7A47',
  Warning: '#9A5800',
  Danger: '#C0391B',
};

const FALLBACK_DARK: ThemePalette = {
  Stage: '#161616',
  StageEdge: '#101011',
  Surface: '#111113',
  SurfaceRaised: '#1A1A1E',
  SurfaceSunken: '#0D0D0F',
  SurfaceHover: '#1F1F24',
  SurfaceActive: '#26262B',
  Hairline: '#26262B',
  HairlineStrong: '#393A41',
  Text: '#F2F2F4',
  TextMuted: '#A9ACB5',
  TextFaint: '#8B8E98',
  TextOnAccent: '#FFFFFF',
  AccentCyan: '#B60651',
  AccentCyanHover: '#CC0A5D',
  AccentCyanPress: '#9E0547',
  AccentCyanSoft: '#3C0E23',
  AccentCyanLine: '#FF4F9D',
  Success: '#4CC38A',
  Warning: '#F0A43A',
  Danger: '#FF7A5C',
};

const FALLBACK_CYAN_METAL: RawMetalData = {
  bands: [
    { pos: 0.0, hex: '#19BEF3' },
    { pos: 0.12, hex: '#2ACCF8' },
    { pos: 0.26, hex: '#4FE2FD' },
    { pos: 0.38, hex: '#27C7F7' },
    { pos: 0.56, hex: '#15B5EE' },
    { pos: 0.74, hex: '#33D1FA' },
    { pos: 0.88, hex: '#1DBFF3' },
    { pos: 1.0, hex: '#11ADE9' },
  ],
  ink: { hex: '#06222B' },
  ink2: { hex: '#0B3A46' },
};

const FALLBACK_CRIMSON_METAL: RawMetalData = {
  bands: [
    { pos: 0.0, hex: '#A90246' },
    { pos: 0.12, hex: '#B8054F' },
    { pos: 0.26, hex: '#CF0D61' },
    { pos: 0.38, hex: '#BA0652' },
    { pos: 0.56, hex: '#AC0349' },
    { pos: 0.74, hex: '#C4095A' },
    { pos: 0.88, hex: '#B30450' },
    { pos: 1.0, hex: '#A40144' },
  ],
  ink: { hex: '#FFFFFF' },
  ink2: { hex: '#FFEAF3' },
};

export class ThemeManager {
  private static sInstance: ThemeManager | null = null;
  private lightPalette: ThemePalette = FALLBACK_LIGHT;
  private darkPalette: ThemePalette = FALLBACK_DARK;
  private cyanMetal: RawMetalData = FALLBACK_CYAN_METAL;
  private crimsonMetal: RawMetalData = FALLBACK_CRIMSON_METAL;
  private mode: JanusThemeMode = 'light';

  static instance(): ThemeManager {
    if (!ThemeManager.sInstance) {
      ThemeManager.sInstance = new ThemeManager();
    }
    return ThemeManager.sInstance;
  }

  loadFromContext(context: common.UIAbilityContext): void {
    try {
      const bytes = context.resourceManager.getRawFileContentSync('theme-tokens.json');
      const decoder = util.TextDecoder.create('utf-8');
      const text = decoder.decodeToString(bytes);
      const parsed = JSON.parse(text) as RawThemeTokensJson;
      if (parsed.light && parsed.dark) {
        this.lightPalette = parsed.light;
        this.darkPalette = parsed.dark;
      }
      if (parsed.metal?.cyan?.bands && parsed.metal.cyan.bands.length === 8) {
        this.cyanMetal = parsed.metal.cyan;
      }
      if (parsed.metal?.crimson?.bands && parsed.metal.crimson.bands.length === 8) {
        this.crimsonMetal = parsed.metal.crimson;
      }
    } catch {
      // Fallback to static design tokens matching ThemeTokens.cpp.
    }
    AppStorage.setOrCreate('themeMode', this.mode);
  }

  setMode(mode: JanusThemeMode): void {
    this.mode = mode;
    AppStorage.setOrCreate('themeMode', mode);
  }

  getMode(): JanusThemeMode {
    return this.mode;
  }

  palette(modeOverride?: JanusThemeMode): ThemePalette {
    const m = modeOverride ?? this.mode;
    return m === 'dark' ? this.darkPalette : this.lightPalette;
  }

  titleMetal(modeOverride?: JanusThemeMode): MetalSpec {
    const m = modeOverride ?? this.mode;
    const isDark = m === 'dark';
    const src = isDark ? this.crimsonMetal : this.cyanMetal;
    return {
      bands: src.bands.map((b): MetalStop => ({ pos: b.pos, hex: b.hex })),
      ink: src.ink.hex,
      ink2: src.ink2.hex,
      edge: isDark ? '#FF4F9D' : '#0089C7',
    };
  }

  statusMetal(modeOverride?: JanusThemeMode): MetalSpec {
    const m = modeOverride ?? this.mode;
    const isDark = m === 'dark';
    const src = isDark ? this.cyanMetal : this.crimsonMetal;
    return {
      bands: src.bands.map((b): MetalStop => ({ pos: b.pos, hex: b.hex })),
      ink: src.ink.hex,
      ink2: src.ink2.hex,
      edge: isDark ? '#52E4FC' : '#86043C',
    };
  }
}
