#include "mtic.h"
#include <math.h>

void simulate_mtic(int nodes, NodeResult *result) {
    double base_error = 1.8;

    for (int k = 0; k < MAX_K; k++) {
        double decay = exp(-0.3 * (k + 1));
        double node_gain = 1.0 / sqrt(nodes);

        result->rmse[k] = 1.05 + base_error * decay * node_gain;
    }
}