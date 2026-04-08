#include <stdio.h>
#include "mtic.h"

void save_convergence() {
    FILE *fp = fopen("output/mtic_convergence.csv", "w");
    fprintf(fp, "K,N3,N5,N8,N12\n");

    NodeResult r3, r5, r8, r12;

    simulate_mtic(3, &r3);
    simulate_mtic(5, &r5);
    simulate_mtic(8, &r8);
    simulate_mtic(12, &r12);

    for (int k = 0; k < MAX_K; k++) {
        fprintf(fp, "%d,%.3f,%.3f,%.3f,%.3f\n",
                k+1,
                r3.rmse[k],
                r5.rmse[k],
                r8.rmse[k],
                r12.rmse[k]);
    }

    fclose(fp);
}