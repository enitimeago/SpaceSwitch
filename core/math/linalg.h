// Small dense linear algebra: eigen solvers, linear systems, matrix inverses, median.
#pragma once
#include <vector>

#include "core/math/mat.h"

namespace lhsync {

// Largest system MinEig and Solve take.
constexpr int kMaxDof = 6;

// Symmetric 4 x 4 A: the eigenvector of the largest eigenvalue (cyclic Jacobi, at most 50 sweeps, stops when the
// squared off-diagonal sum is under 1e-30).
void MaxEigVec4(const double A[4][4], double v[4]);

// Symmetric n x n A, n <= kMaxDof: the smallest eigenvalue (cyclic Jacobi as MaxEigVec4).
double MinEig(const double A[kMaxDof][kMaxDof], int n);

// A x = b for n <= kMaxDof: Gauss-Jordan elimination with partial pivoting. false when a pivot is under 1e-300.
bool Solve(const double A[kMaxDof][kMaxDof], const double *b, double *x, int n);

// Inverse of a 3 x 3 matrix by cofactors. false when |det| is not above 1e-300.
bool Inv3(const M3 &a, M3 &o);


// Median of v; the mean of the two middle values for an even count; 0 for an empty v.
double Median(std::vector<double> v);

}  // namespace lhsync
