package javax.microedition.m3g;

public abstract class Node extends Transformable {
    private Node parent;
    private boolean renderingEnabled = true;

    public Node getParent() { return parent; }
    void setParent(Node p) { this.parent = p; }
    public void setRenderingEnable(boolean enable) { this.renderingEnabled = enable; }
    public boolean isRenderingEnabled() { return renderingEnabled; }

    public boolean getTransformTo(Node target, Transform transform) {
        transform.setIdentity();
        getCompositeTransform(transform);
        return true;
    }
}
