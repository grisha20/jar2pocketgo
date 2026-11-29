package javax.microedition.m3g;

public class Mesh extends Node {
    private final VertexBuffer vertices;
    private final IndexBuffer[] submeshes;
    private final Appearance[] appearances;

    public Mesh(VertexBuffer vertices, IndexBuffer submesh, Appearance appearance) {
        if (vertices == null || submesh == null) throw new NullPointerException();
        this.vertices = vertices;
        this.submeshes = new IndexBuffer[] { submesh };
        this.appearances = new Appearance[] { appearance };
    }

    public Mesh(VertexBuffer vertices, IndexBuffer[] submeshes, Appearance[] appearances) {
        if (vertices == null || submeshes == null) throw new NullPointerException();
        this.vertices = vertices;
        this.submeshes = new IndexBuffer[submeshes.length];
        System.arraycopy(submeshes, 0, this.submeshes, 0, submeshes.length);
        this.appearances = new Appearance[submeshes.length];
        if (appearances != null) {
            for (int i = 0; i < submeshes.length && i < appearances.length; i++) {
                this.appearances[i] = appearances[i];
            }
        }
    }

    public VertexBuffer getVertexBuffer() { return vertices; }
    public int getSubmeshCount() { return submeshes.length; }
    public IndexBuffer getIndexBuffer(int index) { return submeshes[index]; }
    public Appearance getAppearance(int index) { return appearances[index]; }
    public void setAppearance(int index, Appearance appearance) { appearances[index] = appearance; }
}
