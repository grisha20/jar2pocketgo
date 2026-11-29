package javax.microedition.lcdui;

public class Ticker {
    private String str;

    public Ticker(String str) {
        setString(str);
    }

    public void setString(String str) {
        this.str = str != null ? str : "";
    }

    public String getString() {
        return str;
    }
}
