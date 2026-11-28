package android.content;

public class ContextWrapper extends Context {
    final Context base;

    public ContextWrapper(Context base) {
        super(base.owner, base.id);
        this.base = base;
    }

    @Override
    public Object getSystemService(String name) {
        return base.getSystemService(name);
    }
}
