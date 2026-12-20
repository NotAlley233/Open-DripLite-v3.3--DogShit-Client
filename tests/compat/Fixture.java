import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Path;
import org.lwjgl.opengl.GL11;
import org.lwjgl.opengl.GL11C;
import org.lwjgl.opengl.WindowsContextImplementation;
import org.lwjgl.system.JNI;

// One source, rewritten to independent JVM names by host_profiles.py. Only
// the selected gamma field is exposed under the expected name and descriptor.
class Player {}
class Level {}
class Gui { int ticks; }
class Marker {}
class Timer { float millis = 50; }
class Option { Object value = Double.valueOf(0.5); }
class Settings {
    float legacy = 0.5f;
    double direct = 0.5;
    Option boxed = new Option();

    double gamma(int selector) {
        if (selector < 25) return legacy;
        if (selector < 43) return direct;
        return (Double) boxed.value;
    }
}
class Client {
    static Client instance = new Client();
    Settings settings = new Settings();
    Player player = new Player();
    Level level = new Level();
    Gui gui = new Gui();
    Timer timer = new Timer();
    Marker marker = new Marker();
}

public final class Fixture {
    private static native int loadClient(String path);
    private static native int startClient(int version, boolean enabled);
    private static native int stopClient();
    private static final ByteBuffer peer = ByteBuffer.allocateDirect(8).order(ByteOrder.nativeOrder());
    private static long address;

    private static void require(boolean ok, String step) {
        if (!ok) throw new AssertionError(step);
    }

    private static void swap() throws InterruptedException {
        Thread.sleep(18);
        if (address == 0) WindowsContextImplementation.swap(peer);
        else JNI.invokePV(2, address);
    }

    public static void main(String[] args) throws Exception {
        Path libs = Path.of(args[0]);
        int selector = Integer.parseInt(args[2]);
        int family = selector < 25 ? 0 : 1;
        if (family == 0) {
            System.load(libs.resolve("lwjgl64.dll").toString());
            GL11.clearCalls();
        } else {
            System.load(libs.resolve("glfw.dll").toString());
            System.load(libs.resolve("lwjgl.dll").toString());
            System.load(libs.resolve("lwjgl_opengl.dll").toString());
            GL11C.glClear(0);
            address = JNI.address(true);
            require(address != 0, "fixture address");
        }
        swap();
        Client client = Client.instance;
        require(client.settings.gamma(selector) == 0.5, "initial value");
        require(loadClient(args[1]) == 0, "load");
        require(startClient(1 - family, true) == 4, "wrong family accepted");
        if (args[3].equals("reject")) {
            require(startClient(family, true) == 4, "invalid layout accepted");
            require(client.settings.gamma(selector) == 0.5, "rejected layout modified");
            return;
        }
        for (int pass = 0; pass < 2; ++pass) {
            int result = startClient(family, true);
            require(result == 0, "start returned " + result);
            if (pass == 0) {
                System.out.println("ready");
                require("continue".equals(new BufferedReader(new InputStreamReader(System.in)).readLine()),
                        "control probe");
            }
            swap();
            require(client.settings.gamma(selector) == 0.5, "first frame");
            swap();
            require(client.settings.gamma(selector) > 0.5, "gamma update");
            client.gui.ticks++;
            require(stopClient() == 0, "stop");
            swap();
            require(client.settings.gamma(selector) == 0.5, "restore");
        }
    }
}
