/*
 * BitClient live code reload.
 *
 * Compares build/classes/java/main against the snapshot of what the running game was
 * last given, attaches to the game's JDWP port (localhost only) and redefines every
 * changed class that is already loaded. Standard HotSpot redefinition: method bodies
 * may change; adding/removing fields, methods or classes needs a restart, as do
 * mixins (they are woven into Minecraft classes, not loaded as themselves).
 *
 * Usage: java HotSwap.java <classesDir> <stateFile> <port> [--baseline | --skip-mixins | --only=Name,...]
 */

import com.sun.jdi.Bootstrap;
import com.sun.jdi.ReferenceType;
import com.sun.jdi.VirtualMachine;
import com.sun.jdi.connect.AttachingConnector;
import com.sun.jdi.connect.Connector;

import java.io.IOException;
import java.io.Reader;
import java.io.Writer;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.MessageDigest;
import java.util.*;
import java.util.stream.Stream;

public class HotSwap {
    public static void main(String[] args) throws Exception {
        Path classes = Path.of(args[0]);
        Path state = Path.of(args[1]);
        int port = Integer.parseInt(args[2]);
        boolean baseline = args.length > 3 && args[3].equals("--baseline");
        // --skip-mixins: swap the plain classes even though mixins changed too (the mixins stay as the game loaded them
        // until a restart). Only safe when the swapped classes do not need the mixin change -- the caller's call.
        boolean skipMixins = java.util.Arrays.asList(args).contains("--skip-mixins");
        // --only=Name[,Name...]: swap just the changed classes whose name contains one of these (everything else -- new
        // classes, mixins, other edits -- is left for the next restart). The caller vouches they stand alone.
        String only = java.util.Arrays.stream(args).filter(a -> a.startsWith("--only=")).map(a -> a.substring(7)).findFirst().orElse(null);

        Map<String, String> now = hashAll(classes);
        Properties old = new Properties();
        if (Files.exists(state)) try (Reader r = Files.newBufferedReader(state)) { old.load(r); }

        if (baseline || old.isEmpty()) {
            save(state, now);
            System.out.println("Baseline saved (" + now.size() + " classes). Future runs swap anything that differs from this.");
            return;
        }

        List<String> changed = new ArrayList<>(), added = new ArrayList<>(), mixins = new ArrayList<>();
        for (var e : now.entrySet()) {
            String prev = old.getProperty(e.getKey());
            if (prev == null) added.add(e.getKey());
            else if (!prev.equals(e.getValue())) {
                if (e.getKey().contains(".mixin.") || e.getKey().contains(".mixininterface.")) mixins.add(e.getKey());
                else changed.add(e.getKey());
            }
        }

        if (only != null) {
            List<String> names = java.util.Arrays.asList(only.split(","));
            changed.removeIf(c -> names.stream().noneMatch(c::contains));
            added.forEach(c -> System.out.println("left for restart (new class): " + c));
            mixins.forEach(c -> System.out.println("left for restart (mixin): " + c));
            added.clear();
            mixins.clear();
        }

        if (changed.isEmpty() && added.isEmpty() && mixins.isEmpty()) {
            System.out.println("No code changes since the last swap.");
            return;
        }
        added.forEach(c -> System.out.println("NEW CLASS (needs restart): " + c));
        mixins.forEach(c -> System.out.println("MIXIN CHANGED (needs restart): " + c));

        if (changed.isEmpty()) { System.out.println("Nothing that can be swapped live."); System.exit(2); }
        if (!added.isEmpty() || (!mixins.isEmpty() && !skipMixins)) {
            // Changed classes may call the new ones, which the running game does not have (NoClassDefFoundError).
            System.out.println("NOT SWAPPED: this change set includes new classes or mixins -> restart + install.bat.");
            changed.forEach(c -> System.out.println("  held back: " + c));
            System.exit(2);
        }

        VirtualMachine vm = attach(port);
        int exit = 0;
        try {
            Map<ReferenceType, byte[]> swap = new LinkedHashMap<>();
            List<String> notLoaded = new ArrayList<>();
            for (String name : changed) {
                List<ReferenceType> types = vm.classesByName(name);
                if (types.isEmpty()) { notLoaded.add(name); continue; }
                byte[] bytes = Files.readAllBytes(classes.resolve(name.replace('.', '/') + ".class"));
                for (ReferenceType t : types) swap.put(t, bytes);
            }

            if (!swap.isEmpty()) {
                try {
                    vm.redefineClasses(swap);
                } catch (UnsupportedOperationException | LinkageError | IllegalArgumentException ex) {
                    System.out.println("SWAP REFUSED by the JVM: " + ex);
                    System.out.println("Usually a field/method was added or removed, or a signature changed -> restart the game.");
                    exit = 1;
                    return;
                }
                swap.keySet().stream().map(ReferenceType::name).distinct().forEach(n -> System.out.println("swapped: " + n));
            }
            notLoaded.forEach(n -> System.out.println("not loaded yet (game will load the OLD copy from the jar until restart): " + n));

            // Record what the game now runs: swapped classes take their new hash; everything else keeps the old one.
            Map<String, String> next = new TreeMap<>();
            for (String k : old.stringPropertyNames()) next.put(k, old.getProperty(k));
            Set<String> swappedNames = new HashSet<>();
            swap.keySet().forEach(t -> swappedNames.add(t.name()));
            for (String n : swappedNames) next.put(n, now.get(n));
            save(state, next);
            System.out.println("Done: " + swappedNames.size() + " class(es) live.");
        } finally {
            vm.dispose(); // detach only; the game keeps running
            if (exit != 0) System.exit(exit);
        }
    }

    static VirtualMachine attach(int port) throws Exception {
        AttachingConnector c = Bootstrap.virtualMachineManager().attachingConnectors().stream()
            .filter(x -> x.name().equals("com.sun.jdi.SocketAttach")).findFirst().orElseThrow();
        Map<String, Connector.Argument> a = c.defaultArguments();
        a.get("hostname").setValue("127.0.0.1");
        a.get("port").setValue(Integer.toString(port));
        a.get("timeout").setValue("5000");
        try {
            return c.attach(a);
        } catch (IOException e) {
            System.out.println("Could not reach the game on port " + port + ". Is BitClient running (launched with the debug port)?");
            System.exit(3);
            return null;
        }
    }

    static Map<String, String> hashAll(Path root) throws Exception {
        Map<String, String> out = new TreeMap<>();
        MessageDigest md = MessageDigest.getInstance("SHA-256");
        try (Stream<Path> s = Files.walk(root)) {
            for (Path p : (Iterable<Path>) s.filter(f -> f.toString().endsWith(".class"))::iterator) {
                String rel = root.relativize(p).toString().replace('\\', '/');
                String name = rel.substring(0, rel.length() - ".class".length()).replace('/', '.');
                out.put(name, HexFormat.of().formatHex(md.digest(Files.readAllBytes(p))));
            }
        }
        return out;
    }

    static void save(Path state, Map<String, String> m) throws IOException {
        Properties p = new Properties();
        m.forEach(p::setProperty);
        Path dir = state.toAbsolutePath().getParent();
        if (dir != null) Files.createDirectories(dir);
        try (Writer w = Files.newBufferedWriter(state)) { p.store(w, "classes the running game has"); }
    }
}
