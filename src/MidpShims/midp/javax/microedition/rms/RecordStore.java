package javax.microedition.rms;

import jar2pocketgo.NativeBridge;
import org.teavm.interop.Address;
import java.util.Vector;

public class RecordStore {
    public static final int AUTHMODE_PRIVATE = 0;
    public static final int AUTHMODE_ANY     = 1;

    private int handle;
    private final String name;
    private boolean open;
    private final Vector<RecordListener> listeners = new Vector<RecordListener>();

    private RecordStore(int handle, String name) {
        this.handle = handle;
        this.name = name;
        this.open = true;
    }

    public static RecordStore openRecordStore(String recordStoreName, boolean createIfNecessary)
            throws RecordStoreException {
        if (recordStoreName == null || recordStoreName.length() == 0) {
            throw new IllegalArgumentException();
        }
        byte[] nm = NativeBridge.toUtf8(recordStoreName);
        int h = NativeBridge.cRmsOpen(Address.ofData(nm), nm.length, createIfNecessary ? 1 : 0);
        if (h <= 0) {
            throw new RecordStoreNotFoundException("Not found: " + recordStoreName);
        }
        return new RecordStore(h, recordStoreName);
    }

    public static RecordStore openRecordStore(String recordStoreName, boolean createIfNecessary,
                                              int authmode, boolean writable)
            throws RecordStoreException {
        return openRecordStore(recordStoreName, createIfNecessary);
    }

    public static RecordStore openRecordStore(String recordStoreName, String vendorName,
                                              String suiteName) throws RecordStoreException {
        return openRecordStore(recordStoreName, false);
    }

    public static void deleteRecordStore(String recordStoreName) throws RecordStoreException {
        if (recordStoreName == null) throw new IllegalArgumentException();
        byte[] nm = NativeBridge.toUtf8(recordStoreName);
        NativeBridge.cRmsDeleteStore(Address.ofData(nm), nm.length);
    }

    public static String[] listRecordStores() {
        byte[] buf = new byte[4096];
        int[] outLen = new int[1];
        int count = NativeBridge.cRmsListStores(Address.ofData(buf), buf.length, Address.ofData(outLen));
        if (count <= 0) return null;
        int total = outLen[0];
        if (total > buf.length) {
            buf = new byte[total];
            count = NativeBridge.cRmsListStores(Address.ofData(buf), buf.length, Address.ofData(outLen));
            if (count <= 0) return null;
            total = Math.min(outLen[0], buf.length);
        }
        String[] res = new String[count];
        int idx = 0, start = 0;
        for (int i = 0; i < total && idx < count; i++) {
            if (buf[i] == 0) {
                try {
                    res[idx++] = new String(buf, start, i - start, "UTF-8");
                } catch (Exception e) {
                    res[idx++] = new String(buf, start, i - start);
                }
                start = i + 1;
            }
        }
        if (idx == 0) return null;
        if (idx < count) {
            String[] shrunk = new String[idx];
            System.arraycopy(res, 0, shrunk, 0, idx);
            return shrunk;
        }
        return res;
    }

    private void ensureOpen() throws RecordStoreNotOpenException {
        if (!open || handle <= 0) throw new RecordStoreNotOpenException();
    }

    public void closeRecordStore() throws RecordStoreNotOpenException {
        ensureOpen();
        NativeBridge.cRmsClose(handle);
        handle = -1;
        open = false;
    }

    public String getName() throws RecordStoreNotOpenException { ensureOpen(); return name; }
    public int getVersion() throws RecordStoreNotOpenException { ensureOpen(); return 1; }
    public long getLastModified() throws RecordStoreNotOpenException { ensureOpen(); return 0L; }
    public int getSize() throws RecordStoreNotOpenException { ensureOpen(); return 0; }
    public int getSizeAvailable() throws RecordStoreNotOpenException { ensureOpen(); return 1024 * 1024; }
    public void setMode(int authmode, boolean writable) throws RecordStoreException { ensureOpen(); }

    public int getNumRecords() throws RecordStoreNotOpenException {
        ensureOpen();
        return NativeBridge.cRmsNumRecords(handle);
    }

    public int getNextRecordID() throws RecordStoreNotOpenException {
        ensureOpen();
        return NativeBridge.cRmsNextId(handle);
    }

    public int getRecordSize(int recordId) throws RecordStoreNotOpenException, InvalidRecordIDException {
        ensureOpen();
        int sz = NativeBridge.cRmsGetSize(handle, recordId);
        if (sz < 0) throw new InvalidRecordIDException();
        return sz;
    }

    public byte[] getRecord(int recordId) throws RecordStoreException {
        int sz = getRecordSize(recordId);
        byte[] buf = new byte[sz];
        if (sz > 0) {
            int got = NativeBridge.cRmsGetRecord(handle, recordId, Address.ofData(buf), sz);
            if (got < 0) throw new InvalidRecordIDException();
        }
        return buf;
    }

    public int getRecord(int recordId, byte[] buffer, int offset) throws RecordStoreException {
        int sz = getRecordSize(recordId);
        if (sz > 0) {
            if (buffer == null || offset < 0 || offset + sz > buffer.length) {
                throw new ArrayIndexOutOfBoundsException();
            }
            int got = NativeBridge.cRmsGetRecord(handle, recordId, Address.ofData(buffer).add(offset), sz);
            if (got < 0) throw new InvalidRecordIDException();
        }
        return sz;
    }

    public int addRecord(byte[] data, int offset, int numBytes) throws RecordStoreException {
        ensureOpen();
        if (numBytes < 0) throw new IllegalArgumentException();
        Address ptr = (numBytes > 0 && data != null) ? Address.ofData(data).add(offset) : Address.fromInt(0);
        int id = NativeBridge.cRmsAddRecord(handle, ptr, numBytes);
        if (id <= 0) throw new RecordStoreException("addRecord failed");
        for (int i = 0; i < listeners.size(); i++) listeners.elementAt(i).recordAdded(this, id);
        return id;
    }

    public void setRecord(int recordId, byte[] newData, int offset, int numBytes)
            throws RecordStoreException {
        ensureOpen();
        if (numBytes < 0) throw new IllegalArgumentException();
        Address ptr = (numBytes > 0 && newData != null) ? Address.ofData(newData).add(offset) : Address.fromInt(0);
        if (NativeBridge.cRmsSetRecord(handle, recordId, ptr, numBytes) == 0) {
            throw new InvalidRecordIDException();
        }
        for (int i = 0; i < listeners.size(); i++) listeners.elementAt(i).recordChanged(this, recordId);
    }

    public void deleteRecord(int recordId) throws RecordStoreException {
        ensureOpen();
        if (NativeBridge.cRmsDeleteRecord(handle, recordId) == 0) {
            throw new InvalidRecordIDException();
        }
        for (int i = 0; i < listeners.size(); i++) listeners.elementAt(i).recordDeleted(this, recordId);
    }

    public void addRecordListener(RecordListener listener) {
        if (listener != null && !listeners.contains(listener)) listeners.addElement(listener);
    }

    public void removeRecordListener(RecordListener listener) {
        listeners.removeElement(listener);
    }

    public RecordEnumeration enumerateRecords(RecordFilter filter, RecordComparator comparator,
                                              boolean keepUpdated) throws RecordStoreNotOpenException {
        ensureOpen();
        return new SimpleRecordEnumeration(this, filter, comparator, keepUpdated);
    }

    int[] internalListIds() throws RecordStoreNotOpenException {
        ensureOpen();
        int cnt = NativeBridge.cRmsNumRecords(handle);
        if (cnt <= 0) return new int[0];
        int[] ids = new int[cnt];
        int actual = NativeBridge.cRmsListIds(handle, Address.ofData(ids), cnt);
        if (actual < cnt) {
            int[] shrunk = new int[Math.max(0, actual)];
            if (actual > 0) System.arraycopy(ids, 0, shrunk, 0, actual);
            return shrunk;
        }
        return ids;
    }

    private static final class SimpleRecordEnumeration implements RecordEnumeration {
        private final RecordStore store;
        private final RecordFilter filter;
        private final RecordComparator comparator;
        private boolean keepUpdated;
        private int[] ids = new int[0];
        private int cursor = 0;

        SimpleRecordEnumeration(RecordStore s, RecordFilter f, RecordComparator c, boolean ku) {
            this.store = s;
            this.filter = f;
            this.comparator = c;
            this.keepUpdated = ku;
            rebuild();
        }

        @Override public int numRecords() { return ids.length; }
        @Override public boolean hasNextElement() { return cursor < ids.length; }
        @Override public boolean hasPreviousElement() { return cursor > 0; }
        @Override public void reset() { cursor = 0; }
        @Override public void keepUpdated(boolean ku) { keepUpdated = ku; }
        @Override public boolean isKeptUpdated() { return keepUpdated; }
        @Override public void destroy() { ids = new int[0]; }

        @Override
        public void rebuild() {
            try {
                int[] all = store.internalListIds();
                if (filter == null) {
                    ids = all;
                } else {
                    int[] tmp = new int[all.length];
                    int n = 0;
                    for (int id : all) {
                        byte[] rec = store.getRecord(id);
                        if (filter.matches(rec)) tmp[n++] = id;
                    }
                    ids = new int[n];
                    System.arraycopy(tmp, 0, ids, 0, n);
                }
                if (comparator != null && ids.length > 1) {
                    for (int i = 0; i < ids.length - 1; i++) {
                        for (int j = i + 1; j < ids.length; j++) {
                            if (comparator.compare(store.getRecord(ids[i]), store.getRecord(ids[j])) > 0) {
                                int t = ids[i]; ids[i] = ids[j]; ids[j] = t;
                            }
                        }
                    }
                }
                cursor = 0;
            } catch (Exception ignored) {
                ids = new int[0];
                cursor = 0;
            }
        }

        @Override
        public int nextRecordId() throws InvalidRecordIDException {
            if (cursor >= ids.length) throw new InvalidRecordIDException();
            return ids[cursor++];
        }

        @Override
        public byte[] nextRecord() throws RecordStoreException {
            return store.getRecord(nextRecordId());
        }

        @Override
        public int previousRecordId() throws InvalidRecordIDException {
            if (cursor <= 0) throw new InvalidRecordIDException();
            return ids[--cursor];
        }

        @Override
        public byte[] previousRecord() throws RecordStoreException {
            return store.getRecord(previousRecordId());
        }
    }
}
