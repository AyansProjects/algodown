/* Compile in the same translation unit as the generated functions, so the
 * comparison sees binary64 values before the target's display formatting. */
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#ifdef _OPENMP
#include <omp.h>
#endif

#define main generated_main
#ifdef __cplusplus
#include "numerical_vectors.cpp"
#else
#include "numerical_vectors.c"
#endif
#undef main

static int failures;
static void check(int ok, const char* message) {
    if (!ok) {
        fprintf(stderr, "failed: %s\n", message);
        ++failures;
    }
}

static uint64_t bits(double x) {
    uint64_t u;
    memcpy(&u, &x, sizeof u);
    return u;
}

static int within(double actual, double expected, unsigned tolerance) {
    if (isnan(expected)) return isnan(actual);
    if (!isfinite(expected) || expected == 0.0) return bits(actual) == bits(expected);
    if (!isfinite(actual) || (signbit(actual) != signbit(expected))) return 0;
    uint64_t a = bits(actual), b = bits(expected);
    return (a < b ? b - a : a - b) <= tolerance;
}

static void check_operations(void) {
    char line[256], name[16];
    unsigned count = 0;
    while (fgets(line, sizeof line, stdin)) {
        if (line[0] == '#') continue;
        double a, b, c, expected, actual;
        unsigned limit;
        int n = sscanf(line, "%15s %lf %u %lf %lf %lf", name, &expected, &limit, &a, &b, &c);
        if (n == 6 && !strcmp(name, "fma")) {
            actual = combine(a, b, c);
            if (!FAST && expected == -0x1p-104) expected = 0.0;
        } else if (n == 4 && !strcmp(name, "sin")) actual = math_sin(a);
        else if (n == 4 && !strcmp(name, "cos")) actual = math_cos(a);
        else if (n == 4 && !strcmp(name, "log")) actual = math_log(a);
        else if (n == 4 && !strcmp(name, "exp")) actual = math_exp(a);
        else { check(0, line); continue; }
        if (!within(actual, expected, FAST ? limit : 0)) {
            fprintf(stderr, "%s(%.17g): got %a, expected %a\n", name, a, actual, expected);
            ++failures;
        }
        ++count;
    }
    check(count == 26, "missing reference vector");
    check(within(combine(DBL_MAX, 2.0, -DBL_MAX), INFINITY, 0), "overflow before addition");
    check(within(combine(-DBL_MAX, 2.0, DBL_MAX), -INFINITY, 0), "negative overflow");
    check(within(combine(0.0, INFINITY, 1.0), NAN, 0), "invalid product");
    check(within(math_sin(NAN), NAN, 0), "sine of NaN");
    check(within(math_exp(-INFINITY), 0.0, 0), "exponential of negative infinity");
    check(within(math_exp(INFINITY), INFINITY, 0), "exponential of positive infinity");
    check(within(math_log(INFINITY), INFINITY, 0), "logarithm of infinity");
}

static double reduce(const double* samples, size_t count, int workers) {
#ifdef __cplusplus
    std::vector<double> values(samples, samples + count);
    return mdc::parallel_sum(values, workers);
#else
    mdc_list* values = mdc_list_new();
    for (size_t i = 0; i < count; ++i) mdc_list_append(values, mdc_float(samples[i]));
    return mdc_parallel_sum(values, workers);
#endif
}

static void check_tree(void) {
    /* The exact sum is 18.5. The first pair and the second each lose a unit.
     * The absolute input sum is 20000000000000019.5 (spacing 4 at this scale). */
    const double samples[] = {1e16, 1, -1e16, 1, 3, 2, 4, 8, -0.5};
    const double zeros[] = {-0.0, -0.0};
    const double infinities[] = {INFINITY, -INFINITY};
    for (int workers = 1; workers <= 4; workers *= 2) {
#ifdef _OPENMP
        int observed = 0;
#pragma omp parallel num_threads(workers)
        {
#pragma omp single
            observed = omp_get_num_threads();
        }
        check(observed == workers, "requested OpenMP team unavailable");
#endif
        double result = reduce(samples, 9, workers);
        check(result == 16.5, "adjacent pairs, odd carry and cancellation");
        check(fabs(result - 18.5) <= 4 * (nextafter(2e16, INFINITY) - 2e16), "absolute reduction bound");
        check(within(reduce(zeros, 0, workers), 0.0, 0), "empty sum");
        check(within(reduce(zeros, 1, workers), -0.0, 0), "singleton sign");
        check(within(reduce(zeros, 2, workers), -0.0, 0), "negative zero pair");
        check(isnan(reduce(infinities, 2, workers)), "opposite infinities");

        /* Lengths across powers of two. Dyadic inputs keep both sums exact. */
        double xs[257];
        double sum = 0.0, magnitude = 0.0;
        for (int n = 1; n <= 257; ++n) {
            xs[n-1] = ((n * 67) % 103 - 51) / 8.0;
            sum += xs[n-1];
            magnitude += fabs(xs[n-1]);
            if (n > 9 && n != 31 && n != 32 && n != 33 && n < 255) continue;
            double bound = ceil(log2(n < 2 ? 2.0 : (double)n)) * (nextafter(magnitude, INFINITY) - magnitude);
            check(fabs(reduce(xs, (size_t)n, workers) - sum) <= bound, "dyadic reduction bound");
        }
    }
}

int main(void) {
    check_operations();
    check_tree();
    return failures != 0;
}
