package javax.microedition.m3g;

import java.util.Vector;

public class SkinnedMesh extends Mesh {
    private final Group skeleton;
    private final Vector<BoneBinding> bindings = new Vector<BoneBinding>();

    private static final class BoneBinding {
        final Node bone;
        final int weight;
        final int firstVertex;
        final int numVertices;

        BoneBinding(Node bone, int weight, int firstVertex, int numVertices) {
            this.bone = bone;
            this.weight = weight;
            this.firstVertex = firstVertex;
            this.numVertices = numVertices;
        }
    }

    public SkinnedMesh(VertexBuffer vertices, IndexBuffer submesh, Appearance appearance, Group skeleton) {
        super(vertices, submesh, appearance);
        if (skeleton == null) throw new NullPointerException();
        this.skeleton = skeleton;
        this.skeleton.setParent(this);
    }

    public SkinnedMesh(VertexBuffer vertices, IndexBuffer[] submeshes, Appearance[] appearances, Group skeleton) {
        super(vertices, submeshes, appearances);
        if (skeleton == null) throw new NullPointerException();
        this.skeleton = skeleton;
        this.skeleton.setParent(this);
    }

    public Group getSkeleton() {
        return skeleton;
    }

    public void addTransform(Node bone, int weight, int firstVertex, int numVertices) {
        if (bone == null) throw new NullPointerException();
        if (weight <= 0 || numVertices <= 0 || firstVertex < 0) throw new IllegalArgumentException();
        bindings.addElement(new BoneBinding(bone, weight, firstVertex, numVertices));
    }

    public void getBoneTransform(Node bone, Transform transform) {
        if (bone == null || transform == null) throw new NullPointerException();
        bone.getCompositeTransform(transform);
    }

    public int getBoneVertices(Node bone, int[] indices, float[] weights) {
        if (bone == null) throw new NullPointerException();
        int total = 0;
        for (int i = 0; i < bindings.size(); i++) {
            BoneBinding b = bindings.elementAt(i);
            if (b.bone == bone) {
                for (int v = 0; v < b.numVertices; v++) {
                    if (indices != null && total < indices.length) indices[total] = b.firstVertex + v;
                    if (weights != null && total < weights.length) weights[total] = (float) b.weight;
                    total++;
                }
            }
        }
        return total;
    }

    public int animate(int time) {
        super.animate(time);
        if (skeleton != null) skeleton.animate(time);
        return 0;
    }
}
