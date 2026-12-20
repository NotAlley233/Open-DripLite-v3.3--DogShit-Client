package org.lwjgl.system;

public final class JNI {
    public static native void invokePV(long argument, long address);
    public static native long address(boolean isSwap);
    public static native long calls();
}
