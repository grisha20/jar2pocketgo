package javax.microedition.m3g;

public abstract class Node extends Transformable {
    private Node parent;
    private boolean renderingEnabled = true;
    private boolean pickingEnabled = true;
    private int scope = -1;

    public Node getParent() { return parent; }
    void setParent(Node p) { this.parent = p; }
    public void setRenderingEnable(boolean enable) { this.renderingEnabled = enable; }
    public boolean isRenderingEnabled() { return renderingEnabled; }
    public void setPickingEnable(boolean enable) { this.pickingEnabled = enable; }
    public boolean isPickingEnabled() { return pickingEnabled; }
    public void setScope(int scope) { this.scope = scope; }
    public int getScope() { return scope; }

    public boolean getTransformTo(Node target, Transform transform) {
        transform.setIdentity();
        getCompositeTransform(transform);
        return true;
    }
}
