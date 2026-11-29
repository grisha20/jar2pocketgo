package javax.microedition.lcdui;

public class ImageItem extends Item {
    private Image image;
    private String altText;

    public ImageItem(String label, Image img, int layout, String altText) {
        this(label, img, layout, altText, PLAIN);
    }

    public ImageItem(String label, Image img, int layout, String altText, int appearanceMode) {
        super(label);
        this.image = img;
        this.altText = altText;
        setLayout(layout);
    }

    public Image getImage() { return image; }
    public void setImage(Image img) { this.image = img; invalidate(); }
    public String getAltText() { return altText; }
    public void setAltText(String text) { this.altText = text; invalidate(); }

    @Override
    int internalMeasureHeight(Font f, int width) {
        int h = image != null ? image.getHeight() + 4 : f.getHeight() + 4;
        if (getLabel() != null && getLabel().length() > 0) h += f.getHeight() + 2;
        return h;
    }

    @Override
    void internalPaint(Graphics g, int x, int y, int w, boolean focused) {
        Font f = Font.getDefaultFont();
        int cy = y;
        if (getLabel() != null && getLabel().length() > 0) {
            g.setFont(f);
            g.setColor(0x90B0D0);
            g.drawString(getLabel(), x, cy, Graphics.TOP | Graphics.LEFT);
            cy += f.getHeight() + 2;
        }
        if (image != null) {
            g.drawImage(image, x, cy, Graphics.TOP | Graphics.LEFT);
        } else if (altText != null) {
            g.setColor(0xD0D8E0);
            g.drawString(altText, x, cy, Graphics.TOP | Graphics.LEFT);
        }
    }
}
