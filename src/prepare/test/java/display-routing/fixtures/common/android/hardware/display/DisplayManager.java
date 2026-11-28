package android.hardware.display;

import android.os.Handler;
import android.view.Display;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

public class DisplayManager {
    public interface DisplayListener {
        void onDisplayAdded(int id);

        void onDisplayChanged(int id);

        void onDisplayRemoved(int id);
    }

    public final Map<Integer, Display> all = new LinkedHashMap<>();
    final List<DisplayListener> listeners = new ArrayList<>();

    public Display getDisplay(int id) {
        return all.get(id);
    }

    public Display[] getDisplays() {
        return all.values().toArray(new Display[0]);
    }

    public void registerDisplayListener(DisplayListener l, Handler h) {
        listeners.add(l);
    }

    public void add(Display d) {
        all.put(d.id, d);

        for (DisplayListener listener : List.copyOf(listeners)) {
            listener.onDisplayAdded(d.id);
        }
    }

    public void changed(int id) {
        for (DisplayListener listener : List.copyOf(listeners)) {
            listener.onDisplayChanged(id);
        }
    }

    public void remove(int id) {
        all.remove(id);

        for (DisplayListener listener : List.copyOf(listeners)) {
            listener.onDisplayRemoved(id);
        }
    }
}
