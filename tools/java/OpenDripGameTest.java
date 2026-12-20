package org.opendrip.gametests;

import java.awt.image.BufferedImage;
import java.lang.reflect.Method;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.nio.file.StandardCopyOption;
import java.util.UUID;
import java.util.concurrent.Future;
import java.util.concurrent.atomic.AtomicReference;
import javax.imageio.ImageIO;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.Display;
import org.lwjgl.opengl.GL11;

/** Isolated file-command controller for a vanilla Minecraft 1.8.9 test run. */
public final class OpenDripGameTest {
    private static Path root;
    private static Object client;
    private static Class<?> minecraft;

    private static void replace(Path target, byte[] data) throws Exception {
        Path temporary = target.resolveSibling(target.getFileName().toString() + ".tmp");
        Files.write(temporary, data);
        try {
            Files.move(temporary, target, StandardCopyOption.REPLACE_EXISTING,
                       StandardCopyOption.ATOMIC_MOVE);
        } catch (java.nio.file.AtomicMoveNotSupportedException ignored) {
            Files.move(temporary, target, StandardCopyOption.REPLACE_EXISTING);
        }
    }

    private static void result(String id, String text) throws Exception {
        replace(root.resolve("acceptance-result.txt"),
                (id + "\n" + text + "\n").getBytes(StandardCharsets.UTF_8));
    }

    private static String state() throws Exception {
        Object world = minecraft.getField("f").get(client);
        Object player = minecraft.getField("h").get(client);
        Object screen = minecraft.getField("m").get(client);
        String timer = "n/a";
        if (player != null) {
            java.lang.reflect.Field timerField = minecraft.getDeclaredField("Y");
            timerField.setAccessible(true);
            Object value = timerField.get(client);
            timer = String.valueOf(value.getClass().getField("d").getFloat(value));
        }
        return "world=" + (world != null) + " player=" + (player != null)
                + " screen=" + (screen == null ? "null" : screen.getClass().getName())
                + " timerSpeed=" + timer + " display=" + Display.getWidth() + "x" + Display.getHeight();
    }

    private static void screenshot(String name) throws Exception {
        if (!name.matches("[A-Za-z0-9_-]{1,48}")) {
            throw new IllegalArgumentException("Screenshot name must use 1–48 letters, digits, _ or -");
        }
        int width = Display.getWidth();
        int height = Display.getHeight();
        ByteBuffer pixels = BufferUtils.createByteBuffer(width * height * 4);
        int previous = GL11.glGetInteger(GL11.GL_READ_BUFFER);
        GL11.glReadBuffer(GL11.GL_FRONT);
        try {
            GL11.glReadPixels(0, 0, width, height, GL11.GL_RGBA, GL11.GL_UNSIGNED_BYTE, pixels);
        } finally {
            GL11.glReadBuffer(previous);
        }
        BufferedImage image = new BufferedImage(width, height, BufferedImage.TYPE_INT_ARGB);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                int index = (y * width + x) * 4;
                int color = 0xff000000 | (pixels.get(index) & 255) << 16
                        | (pixels.get(index + 1) & 255) << 8 | (pixels.get(index + 2) & 255);
                image.setRGB(x, height - y - 1, color);
            }
        }
        ImageIO.write(image, "png", root.resolve(name + ".png").toFile());
    }

    private static void createWorld(String terrainName) throws Exception {
        if (!terrainName.equals("flat") && !terrainName.equals("default")) {
            throw new IllegalArgumentException("Usage: world flat|default");
        }
        Class<?> settings = Class.forName("adp");
        Class<?> terrain = Class.forName("adr");
        Class<?> mode = Class.forName("adp$a");
        Object terrainType = terrain.getField(terrainName.equals("default") ? "b" : "c").get(null);
        Object options = settings.getConstructor(long.class, mode, boolean.class, boolean.class, terrain)
                .newInstance(1L, mode.getField("c").get(null), true, false, terrainType);
        settings.getMethod("b").invoke(options);
        minecraft.getMethod("a", String.class, String.class, settings)
                .invoke(client, "OpenDripGameTest", "OpenDrip isolated test", options);
    }

    private static void addPracticePlayers(int count, boolean health) throws Exception {
        if (count < 1 || count > 64 || minecraft.getMethod("G").invoke(client) == null) {
            throw new IllegalArgumentException("Expected 1–64 players in an integrated test world");
        }
        Object world = minecraft.getField("f").get(client);
        Object observer = minecraft.getField("h").get(client);
        Class<?> entity = Class.forName("pk");
        Class<?> profile = Class.forName("com.mojang.authlib.GameProfile");
        java.lang.reflect.Constructor<?> constructor =
                Class.forName("bex").getConstructor(Class.forName("adm"), profile);
        Method place = entity.getMethod("b", double.class, double.class, double.class, float.class, float.class);
        Method add = world.getClass().getMethod("a", int.class, entity);
        double baseX = entity.getField("s").getDouble(observer);
        double baseY = entity.getField("t").getDouble(observer);
        double baseZ = entity.getField("u").getDouble(observer);
        double yaw = Math.toRadians(entity.getField("y").getFloat(observer));
        double forwardX = -Math.sin(yaw);
        double forwardZ = Math.cos(yaw);
        double sideX = Math.cos(yaw);
        double sideZ = Math.sin(yaw);
        for (int index = 0; index < count; ++index) {
            int id = -50000 - index;
            if (world.getClass().getMethod("a", int.class).invoke(world, id) != null) {
                throw new IllegalStateException("Practice player entity id is already occupied");
            }
            Object identity = profile.getConstructor(UUID.class, String.class)
                    .newInstance(new UUID(1, index + 1), "Practice" + (index + 1));
            Object actor = constructor.newInstance(world, identity);
            double distance = 8.5 + 4 * (index / 6);
            double lateral = (index % 6 - 2.5) * distance * 0.28;
            double x = baseX + forwardX * distance + sideX * lateral;
            double z = baseZ + forwardZ * distance + sideZ * lateral;
            place.invoke(actor, x, baseY, z, (float) (entity.getField("y").getFloat(observer) + 180.0f), 0.0f);
            if (health) {
                Class.forName("pr").getMethod("i", float.class)
                        .invoke(actor, new float[]{20, 15, 10, 5, 2, 16}[index % 6]);
                if (index % 6 == 5) {
                    Class.forName("wn").getMethod("m", float.class).invoke(actor, 4.0f);
                }
            }
            add.invoke(world, id, actor);
        }
    }

    private static String execute(String text) throws Exception {
        String trimmed = text.trim();
        String[] parts = trimmed.split("\\s+", 3);
        if (parts.length == 0 || trimmed.isEmpty()) {
            throw new IllegalArgumentException("Empty command");
        }
        switch (parts[0]) {
            case "state":
                return state();
            case "world":
                if (parts.length != 2) throw new IllegalArgumentException("Usage: world flat|default");
                createWorld(parts[1]);
                return "world request accepted";
            case "screenshot":
                if (parts.length > 2) throw new IllegalArgumentException("Usage: screenshot [name]");
                screenshot(parts.length == 2 ? parts[1] : "game");
                return "saved " + (parts.length == 2 ? parts[1] : "game") + ".png";
            case "camera": {
                Object player = minecraft.getField("h").get(client);
                if (player == null) throw new IllegalStateException("No local player");
                Class<?> entity = Class.forName("pk");
                return "x=" + entity.getField("s").getDouble(player)
                        + " y=" + entity.getField("t").getDouble(player)
                        + " z=" + entity.getField("u").getDouble(player)
                        + " yaw=" + entity.getField("y").getFloat(player)
                        + " pitch=" + entity.getField("z").getFloat(player);
            }
            case "practice-players": {
                if (parts.length < 2) throw new IllegalArgumentException("Usage: practice-players <count> [health]");
                String[] values = trimmed.split("\\s+");
                if (values.length > 3 || (values.length == 3 && !values[2].equals("health"))) {
                    throw new IllegalArgumentException("Usage: practice-players <count> [health]");
                }
                int count = Integer.parseInt(values[1]);
                addPracticePlayers(count, values.length == 3);
                return "added " + count + " practice players";
            }
            case "players": {
                Object world = minecraft.getField("f").get(client);
                if (world == null) throw new IllegalStateException("No local world");
                Class<?> entity = Class.forName("pk");
                Method get = world.getClass().getMethod("a", int.class);
                StringBuilder output = new StringBuilder();
                for (int index = 0; index < 64; ++index) {
                    Object actor = get.invoke(world, -50000 - index);
                    if (actor == null) continue;
                    if (output.length() > 0) output.append('\n');
                    output.append("player=").append(entity.getMethod("e_").invoke(actor))
                            .append(" x=").append(entity.getField("s").getDouble(actor))
                            .append(" y=").append(entity.getField("t").getDouble(actor))
                            .append(" z=").append(entity.getField("u").getDouble(actor));
                }
                return output.length() == 0 ? "no practice players" : output.toString();
            }
            case "chat": {
                if (parts.length < 2) throw new IllegalArgumentException("Usage: chat <message>");
                Object player = minecraft.getField("h").get(client);
                if (player == null) throw new IllegalStateException("No local player");
                String message = trimmed.substring("chat".length()).trim();
                player.getClass().getMethod("e", String.class).invoke(player, message);
                return "chat request accepted";
            }
            case "focus":
                minecraft.getMethod("n").invoke(client);
                return "focus request accepted";
            case "quit":
                minecraft.getMethod("m").invoke(client);
                return "quit request accepted";
            default:
                throw new IllegalArgumentException("Unknown command: " + parts[0]);
        }
    }

    private static void poll() {
        try {
            minecraft = Class.forName("ave");
            Method current = minecraft.getMethod("A");
            while ((client = current.invoke(null)) == null || !Display.isCreated()
                    || minecraft.getField("k").get(client) == null) {
                Thread.sleep(100);
            }
            replace(root.resolve("acceptance-ready.txt"),
                    ("READY\n" + state() + "\n").getBytes(StandardCharsets.UTF_8));
            Method schedule = minecraft.getMethod("a", Runnable.class);
            while (true) {
                Path request = root.resolve("acceptance-command.txt");
                if (Files.isRegularFile(request)) {
                    byte[] bytes = Files.readAllBytes(request);
                    Files.deleteIfExists(request);
                    String payload = new String(bytes, StandardCharsets.UTF_8);
                    int newline = payload.indexOf('\n');
                    String id = newline < 0 ? "" : payload.substring(0, newline).trim();
                    String text = newline < 0 ? "" : payload.substring(newline + 1).trim();
                    AtomicReference<String> output = new AtomicReference<>();
                    try {
                        Future<?> done = (Future<?>) schedule.invoke(client, (Runnable) () -> {
                            try {
                                output.set("PASS " + execute(text));
                            } catch (Throwable failure) {
                                output.set("FAIL " + failure);
                            }
                        });
                        done.get();
                        result(id, output.get() == null ? "FAIL command produced no result" : output.get());
                    } catch (Throwable failure) {
                        result(id, "FAIL " + failure);
                    }
                }
                Thread.sleep(100);
            }
        } catch (Throwable failure) {
            failure.printStackTrace();
            try {
                replace(root.resolve("acceptance-ready.txt"),
                        ("FAIL\n" + failure + "\n").getBytes(StandardCharsets.UTF_8));
            } catch (Throwable ignored) {
                failure.printStackTrace();
            }
        }
    }

    public static void main(String[] args) throws Exception {
        root = Paths.get(System.getProperty("opendrip.test.dir")).toAbsolutePath();
        Files.createDirectories(root);
        Thread controller = new Thread(OpenDripGameTest::poll, "OpenDrip game test controller");
        controller.setDaemon(true);
        controller.start();
        Class<?> main = Class.forName("net.minecraft.client.main.Main");
        main.getMethod("main", String[].class).invoke(null, (Object) args);
    }
}
