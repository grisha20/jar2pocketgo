package jar2pocketgo;

import org.teavm.interop.Address;
import java.io.ByteArrayInputStream;
import java.io.InputStream;

public final class PakResources {
    public interface ClassFactory {
        Object create();
    }

    private static final int MAX_REGISTERED_CLASSES = 64;
    private static final String[] regNames = new String[MAX_REGISTERED_CLASSES];
    private static final Class<?>[] regClasses = new Class<?>[MAX_REGISTERED_CLASSES];
    private static final ClassFactory[] regFactories = new ClassFactory[MAX_REGISTERED_CLASSES];
    private static int regCount = 0;

    private PakResources() {}

    public static void registerClass(String name, Class<?> cls, ClassFactory factory) {
        if (name == null || cls == null) return;
        for (int i = 0; i < regCount; i++) {
            if (name.equals(regNames[i])) {
                regClasses[i] = cls;
                regFactories[i] = factory;
                return;
            }
        }
        if (regCount < MAX_REGISTERED_CLASSES) {
            regNames[regCount] = name;
            regClasses[regCount] = cls;
            regFactories[regCount] = factory;
            regCount++;
        }
    }

    public static byte[] readAllBytes(String path) {
        if (path == null || path.length() == 0) return null;
        byte[] pbytes = NativeBridge.toUtf8(path);
        int[] outSize = new int[1];
        Address ptr = NativeBridge.cPakRead(Address.ofData(pbytes), pbytes.length, Address.ofData(outSize));
        if (ptr == null || ptr.toLong() == 0L) return null;
        int len = outSize[0];
        if (len < 0) {
            NativeBridge.cPakFree(ptr);
            return null;
        }
        byte[] res = new byte[len];
        if (len > 0) {
            Address.moveMemoryBlock(ptr, Address.ofData(res), len);
        }
        NativeBridge.cPakFree(ptr);
        return res;
    }

    public static InputStream open(String path) {
        byte[] data = readAllBytes(path);
        if (data == null) return null;
        return new ByteArrayInputStream(data);
    }

    /* Target for rewritten Class.getResourceAsStream(String) calls */
    public static InputStream getResourceAsStream(Class<?> cls, String name) {
        if (name == null) return null;
        if (name.startsWith("/")) {
            return open(name);
        }
        String pkgPrefix = "";
        if (cls != null) {
            String cname = cls.getName();
            int dot = cname.lastIndexOf('.');
            if (dot >= 0) {
                pkgPrefix = cname.substring(0, dot + 1).replace('.', '/');
            }
        }
        return open(pkgPrefix + name);
    }

    /* Target for rewritten ClassLoader.getResourceAsStream(String) calls */
    public static InputStream getResourceAsStream(ClassLoader loader, String name) {
        return open(name);
    }

    /* Target for rewritten Class.forName(String) calls (avoids TeaVM C backend ClassInfo.rewind error) */
    public static Class<?> forName(String className) throws ClassNotFoundException {
        if (className == null) throw new ClassNotFoundException("null");
        for (int i = 0; i < regCount; i++) {
            if (className.equals(regNames[i])) {
                return regClasses[i];
            }
        }
        if ("java.lang.Class".equals(className)) return Class.class;
        if ("java.lang.Object".equals(className)) return Object.class;
        if ("java.lang.String".equals(className)) return String.class;
        if ("javax.microedition.lcdui.Canvas".equals(className)) return javax.microedition.lcdui.Canvas.class;
        if ("javax.microedition.lcdui.game.GameCanvas".equals(className)) return javax.microedition.lcdui.game.GameCanvas.class;
        if ("javax.microedition.midlet.MIDlet".equals(className)) return javax.microedition.midlet.MIDlet.class;
        if ("com.nokia.mid.ui.FullCanvas".equals(className)) return com.nokia.mid.ui.FullCanvas.class;
        return Object.class;
    }

    /* Target for rewritten Class.newInstance() calls */
    public static Object newInstance(Class<?> cls) throws InstantiationException, IllegalAccessException {
        if (cls == null) throw new InstantiationException("null");
        for (int i = 0; i < regCount; i++) {
            if (cls == regClasses[i] || cls.equals(regClasses[i])) {
                if (regFactories[i] != null) {
                    return regFactories[i].create();
                }
                throw new InstantiationException(regNames[i]);
            }
        }
        if (cls == Object.class || cls.equals(Object.class)) {
            return new Object();
        }
        throw new InstantiationException(cls.getName());
    }
}
