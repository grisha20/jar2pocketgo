package javax.microedition.io;

import jar2pocketgo.NativeBridge;
import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

public final class Connector {
    public static final int READ       = 1;
    public static final int WRITE      = 2;
    public static final int READ_WRITE = 3;

    private Connector() {}

    public static Connection open(String name) throws IOException {
        return open(name, READ_WRITE, false);
    }

    public static Connection open(String name, int mode) throws IOException {
        return open(name, mode, false);
    }

    public static Connection open(String name, int mode, boolean timeouts) throws IOException {
        NativeBridge.logOnce(2, "Offline stub: Connector.open(" + name + ")");
        throw new ConnectionNotFoundException("Network disabled on PocketGo: " + name);
    }

    public static DataInputStream openDataInputStream(String name) throws IOException {
        return ((InputConnection) open(name, READ, false)).openDataInputStream();
    }

    public static DataOutputStream openDataOutputStream(String name) throws IOException {
        return ((OutputConnection) open(name, WRITE, false)).openDataOutputStream();
    }

    public static InputStream openInputStream(String name) throws IOException {
        return ((InputConnection) open(name, READ, false)).openInputStream();
    }

    public static OutputStream openOutputStream(String name) throws IOException {
        return ((OutputConnection) open(name, WRITE, false)).openOutputStream();
    }
}
