package org.teavm.backend.c.transform;

import java.util.Arrays;
import org.teavm.vm.spi.TeaVMHost;
import org.teavm.vm.spi.TeaVMPlugin;

/**
 * Registers SynchronizedMethodTransformer for the TeaVM C backend so methods
 * marked with ACC_SYNCHRONIZED actually acquire and release object monitors.
 */
public class SynchronizedMethodPlugin implements TeaVMPlugin {
    @Override
    public void install(TeaVMHost host) {
        if (Arrays.asList(host.getPlatformTags()).contains("c")) {
            host.add(new SynchronizedMethodTransformer());
        }
    }
}
