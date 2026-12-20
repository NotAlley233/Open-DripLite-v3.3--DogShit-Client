package org.lwjgl.opengl;

public final class GL11C {
    public static native void glClear(int mask);
    public static native int clearCalls();
    public static native void glBindTexture(int target, int texture);
    public static native int textureCalls();
}
