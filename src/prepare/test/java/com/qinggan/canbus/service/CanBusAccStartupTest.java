package com.qinggan.canbus.service;

import android.net.LocalSocket;

import com.qinggan.canbus.VehicleState;

import java.lang.reflect.Field;
import java.util.List;
import java.util.concurrent.CopyOnWriteArrayList;
import java.util.concurrent.TimeUnit;

/** An unsent first host ACC survives the time before the initial CAN2 lease. */
public final class CanBusAccStartupTest {
    private static long deadline(long milliseconds) {
        return System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(milliseconds);
    }

    private static boolean hasPublishedSnapshot(CanModelBridge bridge, Field snapshot) {
        try {
            return snapshot.get(bridge) != null;
        } catch (IllegalAccessException error) {
            throw new AssertionError(error);
        }
    }

    public static void main(String[] args) throws Exception {
        CanModelBridge bridge = new CanModelBridge();
        // Public readers hide confirmed snapshots while ACC is uncertain.
        Field snapshot = CanModelBridge.class.getDeclaredField("snapshot");

        snapshot.setAccessible(true);
        List<Integer> observed = new CopyOnWriteArrayList<>();

        LocalSocket.initialAcc(0);
        LocalSocket.available(false);
        bridge.setHostAccStatus(2);
        bridge.setHostAccStatus(0);
        bridge.start(
                new CanModelBridge.Listener() {
                    @Override
                    public void onModelState(
                            CanModelBridge source,
                            VehicleState state,
                            int value,
                            long session,
                            long epoch,
                            long revision) {}

                    @Override
                    public void onModelResponse(
                            CanModelBridge source,
                            VehicleState state,
                            int value,
                            long session,
                            long epoch) {}

                    @Override
                    public void onModelAcc(CanModelBridge source, int value) {
                        observed.add(value);
                    }
                });

        try {
            CanBusAccStatusTest.await(
                    () -> LocalSocket.connectsFrom("can-model-bridge") > 0,
                    deadline(700),
                    "bridge did not attempt to connect before the first lease");
            CanBusAccStatusTest.check(
                    LocalSocket.requests(3) == 0, "initial host request sent without a lease");
            long initial = deadline(5000);
            LocalSocket.available(true);
            CanBusAccStatusTest.await(
                    () -> bridge.getAccStatus() == 0 && LocalSocket.requests(3) == 1,
                    initial,
                    "latest initial OFF lost before lease");
            CanBusAccStatusTest.await(
                    () -> !observed.isEmpty(), initial, "initial OFF callback was not delivered");
            CanBusAccStatusTest.check(
                    observed.equals(List.of(0)), "initial OFF contained a transient ON");
            long ready = deadline(5000);
            bridge.setHostAccStatus(2);
            CanBusAccStatusTest.await(
                    () -> bridge.getAccStatus() == 2, ready, "normal host READY was not observed");
            CanBusAccStatusTest.await(
                    () -> observed.size() >= 2, ready, "host READY callback was not delivered");
            CanBusAccStatusTest.check(
                    observed.equals(List.of(0, 2)), "host OFF/READY callbacks differ");
            LocalSocket.available(false);
            CanBusAccStatusTest.await(
                    () -> !hasPublishedSnapshot(bridge, snapshot) && bridge.getAccStatus() == -1,
                    "transport loss did not clear the snapshot and ACC state");
            int sent = LocalSocket.requests(3);
            bridge.setHostAccStatus(0);
            int snapshots = LocalSocket.requests(1);
            // The worker polls every 500 ms; a loaded runner with one processor needs more than
            // the two polling periods that the check waits for.
            long reconnect = deadline(5000);
            LocalSocket.available(true);
            // The next poll runs after any command queued when the first new snapshot was
            // published.
            CanBusAccStatusTest.await(
                    () ->
                            hasPublishedSnapshot(bridge, snapshot)
                                    && LocalSocket.requests(1) >= snapshots + 2,
                    reconnect,
                    "bridge did not publish and continue polling after reconnect");
            CanBusAccStatusTest.check(
                    LocalSocket.requests(3) == sent,
                    "an uncertain later ACC was replayed after reconnect");
            CanBusAccStatusTest.check(
                    bridge.getAccStatus() == -1, "uncertain ACC was made known by replay");
            CanBusAccStatusTest.check(
                    observed.equals(List.of(0, 2)), "uncertain ACC produced a callback");
        } finally {
            bridge.stop();
        }

        System.out.println(
                "first host ACC waits for lease; uncertain later requests do not replay");
    }
}
