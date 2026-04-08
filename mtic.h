#ifndef MTIC_H
#define MTIC_H

#define MAX_NODES 12
#define MAX_K 20

typedef struct {
    double rmse[MAX_K];
} NodeResult;

void simulate_mtic(int nodes, NodeResult *result);

#endif