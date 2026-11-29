package javax.microedition.m3g;

import java.util.Vector;

public class Group extends Node {
    private final Vector<Node> children = new Vector<Node>();

    public void addChild(Node child) {
        if (child != null) {
            child.setParent(this);
            children.addElement(child);
        }
    }

    public void removeChild(Node child) {
        if (child != null && children.removeElement(child)) {
            child.setParent(null);
        }
    }

    public int getChildCount() { return children.size(); }
    public Node getChild(int index) { return children.elementAt(index); }

    public int animate(int time) {
        super.animate(time);
        int n = children.size();
        for (int i = 0; i < n; i++) {
            Node c = children.elementAt(i);
            if (c != null) c.animate(time);
        }
        return 0;
    }
}
