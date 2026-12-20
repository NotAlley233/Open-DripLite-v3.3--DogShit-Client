package org.lwjgl.opengl;

import java.nio.ByteBuffer;

public final class WindowsContextImplementation {
    private static native void nSwapBuffers(ByteBuffer peer);

    public static void swap(ByteBuffer peer) {
        nSwapBuffers(peer);
    }
}
