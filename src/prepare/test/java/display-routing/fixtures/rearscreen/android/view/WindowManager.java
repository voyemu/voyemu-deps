package android.view;

import android.content.Context;

import java.util.IdentityHashMap;
import java.util.Map;

public interface WindowManager extends ViewParent {
    class InvalidDisplayException extends RuntimeException {}

    static WindowManager create(int id) {
        return new Bound(id);
    }

    Display getDefaultDisplay();

    void addView(View view, ViewGroup.LayoutParams params);

    void updateViewLayout(View view, ViewGroup.LayoutParams params);

    void removeView(View view);

    void removeViewImmediate(View view);

    final class Bound implements WindowManager {
        final int id;
        public final Map<View, ViewGroup.LayoutParams> attached = new IdentityHashMap<>();

        Bound(int id) {
            this.id = id;
        }

        @Override
        public Display getDefaultDisplay() {
            return Context.DISPLAYS.getDisplay(id);
        }

        @Override
        public void addView(View view, ViewGroup.LayoutParams params) {
            if (getDefaultDisplay() == null || view.parent != null) {
                throw new InvalidDisplayException();
            }

            attached.put(view, params);
            view.parent = this;
        }

        @Override
        public void updateViewLayout(View view, ViewGroup.LayoutParams params) {
            if (view.parent != this) {
                throw new IllegalArgumentException("not attached");
            }

            attached.put(view, params);
        }

        @Override
        public void removeView(View view) {
            if (attached.remove(view) == null) {
                throw new IllegalArgumentException("not attached");
            }

            view.parent = null;
        }

        @Override
        public void removeViewImmediate(View view) {
            removeView(view);
        }
    }
}
