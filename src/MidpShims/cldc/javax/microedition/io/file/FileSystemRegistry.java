package javax.microedition.io.file;

import java.util.Enumeration;
import java.util.Vector;

public class FileSystemRegistry {
    private FileSystemRegistry() {}

    public static Enumeration listRoots() {
        return new Vector().elements();
    }

    public static boolean addFileSystemListener(FileSystemListener listener) {
        return false;
    }

    public static boolean removeFileSystemListener(FileSystemListener listener) {
        return false;
    }
}
