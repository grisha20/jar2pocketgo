package javax.microedition.lcdui.game;

import javax.microedition.lcdui.Graphics;
import javax.microedition.lcdui.Image;

public class TiledLayer extends Layer {
    private final int columns;
    private final int rows;
    private int cellWidth;
    private int cellHeight;
    private Image sourceImage;
    private int staticTileCount;
    private int[] tileX;
    private int[] tileY;
    private final int[] cells;
    private int[] animTiles = new int[16];
    private int animTileCount = 0;

    public TiledLayer(int columns, int rows, Image image, int tileWidth, int tileHeight) {
        super(columns * tileWidth, rows * tileHeight);
        if (columns < 1 || rows < 1) throw new IllegalArgumentException();
        this.columns = columns;
        this.rows = rows;
        this.cells = new int[columns * rows];
        setStaticTileSet(image, tileWidth, tileHeight);
    }

    public void setStaticTileSet(Image image, int tileWidth, int tileHeight) {
        if (image == null) throw new NullPointerException();
        if (tileWidth < 1 || tileHeight < 1 ||
            image.getWidth() % tileWidth != 0 || image.getHeight() % tileHeight != 0) {
            throw new IllegalArgumentException();
        }
        this.sourceImage = image;
        this.cellWidth = tileWidth;
        this.cellHeight = tileHeight;
        this.width = columns * tileWidth;
        this.height = rows * tileHeight;
        int cols = image.getWidth() / tileWidth;
        int trows = image.getHeight() / tileHeight;
        this.staticTileCount = cols * trows;
        this.tileX = new int[staticTileCount + 1];
        this.tileY = new int[staticTileCount + 1];
        int idx = 1;
        for (int r = 0; r < trows; r++) {
            for (int c = 0; c < cols; c++) {
                tileX[idx] = c * tileWidth;
                tileY[idx] = r * tileHeight;
                idx++;
            }
        }
    }

    public int createAnimatedTile(int staticTileIndex) {
        if (staticTileIndex < 0 || staticTileIndex > staticTileCount) {
            throw new IndexOutOfBoundsException();
        }
        if (animTileCount >= animTiles.length) {
            int[] next = new int[animTiles.length * 2];
            System.arraycopy(animTiles, 0, next, 0, animTiles.length);
            animTiles = next;
        }
        animTiles[animTileCount] = staticTileIndex;
        animTileCount++;
        return -animTileCount;
    }

    public void setAnimatedTile(int animatedTileIndex, int staticTileIndex) {
        int idx = -animatedTileIndex - 1;
        if (idx < 0 || idx >= animTileCount || staticTileIndex < 0 || staticTileIndex > staticTileCount) {
            throw new IndexOutOfBoundsException();
        }
        animTiles[idx] = staticTileIndex;
    }

    public int getAnimatedTile(int animatedTileIndex) {
        int idx = -animatedTileIndex - 1;
        if (idx < 0 || idx >= animTileCount) throw new IndexOutOfBoundsException();
        return animTiles[idx];
    }

    public void setCell(int col, int row, int tileIndex) {
        if (col < 0 || col >= columns || row < 0 || row >= rows) throw new IndexOutOfBoundsException();
        cells[row * columns + col] = tileIndex;
    }

    public int getCell(int col, int row) {
        if (col < 0 || col >= columns || row < 0 || row >= rows) throw new IndexOutOfBoundsException();
        return cells[row * columns + col];
    }

    public void fillCells(int col, int row, int numCols, int numRows, int tileIndex) {
        for (int r = 0; r < numRows; r++) {
            for (int c = 0; c < numCols; c++) {
                setCell(col + c, row + r, tileIndex);
            }
        }
    }

    public final int getCellWidth() { return cellWidth; }
    public final int getCellHeight() { return cellHeight; }
    public final int getColumns() { return columns; }
    public final int getRows() { return rows; }

    @Override
    public void paint(Graphics g) {
        if (!visible) return;
        int clipX0 = g.getClipX();
        int clipY0 = g.getClipY();
        int clipX1 = clipX0 + g.getClipWidth();
        int clipY1 = clipY0 + g.getClipHeight();

        int c0 = Math.max(0, (clipX0 - x) / cellWidth);
        int c1 = Math.min(columns - 1, (clipX1 - 1 - x) / cellWidth);
        int r0 = Math.max(0, (clipY0 - y) / cellHeight);
        int r1 = Math.min(rows - 1, (clipY1 - 1 - y) / cellHeight);

        for (int r = r0; r <= r1; r++) {
            int dy = y + r * cellHeight;
            for (int c = c0; c <= c1; c++) {
                int tid = cells[r * columns + c];
                if (tid < 0) {
                    int aidx = -tid - 1;
                    tid = (aidx >= 0 && aidx < animTileCount) ? animTiles[aidx] : 0;
                }
                if (tid > 0 && tid <= staticTileCount) {
                    g.drawRegion(sourceImage, tileX[tid], tileY[tid], cellWidth, cellHeight,
                                 0, x + c * cellWidth, dy, Graphics.TOP | Graphics.LEFT);
                }
            }
        }
    }
}
