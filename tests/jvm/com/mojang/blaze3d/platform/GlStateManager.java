package com.mojang.blaze3d.platform;

public final class GlStateManager {
    private static final CullState CULL = new CullState();
    private static DepthState DEPTH;
    private static BlendState BLEND;
    private static final TextureState[] TEXTURES = {new TextureState(), new TextureState(),
                                                     new TextureState(), new TextureState()};
    private static int activeTexture;

    private static final class CullState {
        private final BooleanState enable = new BooleanState();
    }

    private static final class DepthState {
        private final BooleanState mode = new BooleanState();
        private int func;
        private boolean mask;
    }

    private static final class BlendState {
        private final BooleanState mode = new BooleanState();
        private int srcRgb, dstRgb, srcAlpha, dstAlpha;
    }

    private static final class BooleanState {
        private boolean enabled;
    }

    private static final class TextureState {
        private int binding;
    }

    public static void setCullEnabled(boolean enabled) {
        CULL.enable.enabled = enabled;
    }

    public static boolean isCullEnabled() {
        return CULL.enable.enabled;
    }

    public static void seedDepthState(boolean enabled, int function, boolean write) {
        if (DEPTH == null) DEPTH = new DepthState();
        DEPTH.mode.enabled = enabled;
        DEPTH.func = function;
        DEPTH.mask = write;
    }

    public static int[] readRasterState() {
        return new int[]{DEPTH.mode.enabled ? 1 : 0, DEPTH.func, DEPTH.mask ? 1 : 0, isCullEnabled() ? 1 : 0};
    }

    public static void clearDepthState() {
        DEPTH = null;
    }

    public static void seedBlendState(boolean enabled, int srcRgb, int dstRgb, int srcAlpha, int dstAlpha) {
        if (BLEND == null) BLEND = new BlendState();
        BLEND.mode.enabled = enabled;
        BLEND.srcRgb = srcRgb;
        BLEND.dstRgb = dstRgb;
        BLEND.srcAlpha = srcAlpha;
        BLEND.dstAlpha = dstAlpha;
    }

    public static int[] readBlendState() {
        return new int[]{BLEND.mode.enabled ? 1 : 0, BLEND.srcRgb, BLEND.dstRgb, BLEND.srcAlpha, BLEND.dstAlpha};
    }

    public static void clearBlendState() {
        BLEND = null;
    }

    public static int[] readTextureCache() {
        return new int[]{activeTexture, TEXTURES[0].binding, TEXTURES[1].binding,
                         TEXTURES[2].binding, TEXTURES[3].binding};
    }

    public static void seedTextureCache(int[] state) {
        activeTexture = state[0];
        for (int i = 0; i < 4; ++i) TEXTURES[i].binding = state[1 + i];
    }
}
