package org.lwjgl.opengl;

public final class GL11 {
    public static void glClear(int mask) { nglClear(mask, 0); }
    public static native void nglClear(int mask, long function);
    public static native int clearCalls();
    public static void glTranslatef(float x, float y, float z) { nglTranslatef(x, y, z, 0); }
    public static native void nglTranslatef(float x, float y, float z, long function);
    public static native void nglScalef(float x, float y, float z, long function);
    public static native void nglColor3f(float r, float g, float b, long function);
    public static native void nglColor4f(float r, float g, float b, float a, long function);
    public static native void nglEnable(int capability, long function);
    public static native void nglDisable(int capability, long function);
    public static native float translationZ();
    public static void glRotatef(float angle, float x, float y, float z) { nglRotatef(angle, x, y, z, 0); }
    public static native void nglRotatef(float angle, float x, float y, float z, long function);
    public static native float rotationAngle();
    public static native void resetCameraTransforms();
    public static native float[] cameraTransforms();
    public static native void nglBindTexture(int target, int texture, long function);
    public static native int textureCalls();
}
