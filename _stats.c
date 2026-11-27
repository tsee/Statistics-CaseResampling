#include "stats.h"
#include <math.h>

#ifndef M_PI
#  define M_PI 3.14159265358979323846264338327950288
#endif

#ifndef M_SQRT2
#  define M_SQRT2 1.41421356237309504880168872420969808
#endif

#ifndef M_LN2
#  define M_LN2 0.693147180559945309417232121458176568
#endif

#define CS_SQRT2PI  2.50662827463100050241576528481104525
#define CS_SQRTPI_2 0.886226925452758013649083741670572591

#if (defined(__STDC_VERSION__) && __STDC_VERSION__ >= 199901L) || (defined(_MSC_VER) && _MSC_VER >= 1800) || defined(__GNUC__) || defined(__clang__)
#  define CS_HAVE_C99_MATH 1
#else
#  define CS_HAVE_C99_MATH 0
#endif

#define SWAP(a,b) tmp=(a);(a)=(b);(b)=tmp;

double
cs_select(double* sample, I32 n, U32 k) {
  U32 i, ir, j, l, mid;
  double a, tmp;

  if (n <= 0)
    return 0.;
  if (k >= (U32)n)
    k = (U32)(n - 1);

  /* Propagate NaN deterministically regardless of element permutation */
  for (i = 0; i < (U32)n; ++i) {
    if (CS_ISNAN(sample[i]))
      return sample[i];
  }

  l = 0;
  ir = n-1;
  while(1) {
    if (ir <= l+1) { 
      if (ir == l+1 && sample[ir] < sample[l]) {
	SWAP(sample[l], sample[ir]);
      }
      return sample[k];
    }
    else {
      mid = (l+ir) >> 1; 
      SWAP(sample[mid], sample[l+1]);
      if (sample[l] > sample[ir]) {
	SWAP(sample[l], sample[ir]);
      }
      if (sample[l+1] > sample[ir]) {
	SWAP(sample[l+1], sample[ir]);
      }
      if (sample[l] > sample[l+1]) {
	SWAP(sample[l], sample[l+1]);
      }
      i = l+1; 
      j = ir;
      a = sample[l+1]; 
      while(1) { 
	do i++; while (sample[i] < a); 
	do j--; while (sample[j] > a); 
	if (j < i)
          break; 
	SWAP(sample[i], sample[j]);
      } 
      sample[l+1] = sample[j]; 
      sample[j] = a;
      if (j >= k)
        ir = j-1; 
      if (j <= k)
        l = i;
    }
  }
}

double
cs_median(double* sample, I32 n)
{
  U32 k;
  if (n <= 0)
    return 0.;
  k = n/2 - !(n & 1);
  return cs_select(sample, n, k);
}


double
cs_first_quartile(double* sample, I32 n)
{
  U32 k;
  if (n <= 0)
    return 0.;
  k = (U32)(n / 4);
  if (k >= (U32)n)
    k = (U32)(n - 1);
  return cs_select(sample, n, k);
}


double
cs_third_quartile(double* sample, I32 n)
{
  U32 k;
  if (n <= 0)
    return 0.;
  k = (U32)(((cs_u64)(U32)n * 3) / 4);
  if (k >= (U32)n)
    k = (U32)(n - 1);
  return cs_select(sample, n, k);
}


double
cs_mean(double* sample, I32 n)
{
  I32 i;
  double sum = 0.;
  double c = 0.;
  int has_nonfinite = 0;

  if (n <= 0)
    return 0.;

  for (i = 0; i < n; ++i) {
    double x = sample[i];
    double t;
    if (!CS_ISFINITE(x))
      has_nonfinite = 1;
    t = sum + x;
    if (CS_ISFINITE(t)) {
      if (fabs(sum) >= fabs(x))
        c += (sum - t) + x;
      else
        c += (x - t) + sum;
    }
    sum = t;
  }

  if (CS_ISFINITE(sum)) {
    double total = sum + c;
    if (CS_ISFINITE(total))
      return total / (double)n;
  }

  if (has_nonfinite)
    return sum / (double)n;

  /* All inputs were finite, but sum overflowed: compute scaled incremental mean */
  {
    double m = 0.;
    for (i = 0; i < n; ++i) {
      double d = (double)(i + 1);
      m = m * ((double)i / d) + sample[i] / d;
    }
    return m;
  }
}

void
do_resample(double* original, I32 n, struct mt* rdgen, double* dest)
{
  I32 i;
  if (n <= 0)
    return;
  for (i = 0; i < n; ++i) {
    dest[i] = original[mt_genrand_bounded(rdgen, (uint32_t)n)];
  }
}

static double
cs_erfc_impl(double x)
{
#if CS_HAVE_C99_MATH
  return erfc(x);
#else
  /* Fallback for pre-C99 compilers */
  if (x < 0.0)
    return 2.0 - cs_erfc_impl(-x);
  if (x > 27.0)
    return 0.0;
  {
    /* Abramowitz & Stegun 7.1.26 */
    const double t = 1.0 / (1.0 + 0.3275911 * x);
    const double poly = t * (0.254829592
      + t * (-0.284496736
      + t * (1.421413741
      + t * (-1.453152027
      + t * 1.061405429))));
    return poly * exp(-x * x);
  }
#endif
}

double
cs_approx_erf(double x)
{
#if CS_HAVE_C99_MATH
  return erf(x);
#else
  if (fabs(x) < 1e-4) {
    const double x2 = x * x;
    return (2.0 / sqrt(M_PI)) * x * (1.0 - x2 / 3.0 + x2 * x2 / 10.0);
  }
  return (x < 0.0) ? -(1.0 - cs_erfc_impl(-x)) : (1.0 - cs_erfc_impl(x));
#endif
}

double
cs_norm_cdf(double z)
{
  return 0.5 * cs_erfc_impl(-z / M_SQRT2);
}

double
cs_norm_ppf(double p)
{
  static const double a1 = -3.969683028665376e+01;
  static const double a2 =  2.209460984245205e+02;
  static const double a3 = -2.759285104469687e+02;
  static const double a4 =  1.383577518672690e+02;
  static const double a5 = -3.066479806614716e+01;
  static const double a6 =  2.506628277459239e+00;

  static const double b1 = -5.447609879822406e+01;
  static const double b2 =  1.615858368580409e+02;
  static const double b3 = -1.556989798598866e+02;
  static const double b4 =  6.680131188771972e+01;
  static const double b5 = -1.328068155288572e+01;

  static const double c1 = -7.784894002430293e-03;
  static const double c2 = -3.223964580411365e-01;
  static const double c3 = -2.400758277161838e+00;
  static const double c4 = -2.549732539343734e+00;
  static const double c5 =  4.374664141464968e+00;
  static const double c6 =  2.938163982698783e+00;

  static const double d1 =  7.784695709041462e-03;
  static const double d2 =  3.224671290700398e-01;
  static const double d3 =  2.445134137142996e+00;
  static const double d4 =  3.754408661907416e+00;

  const double p_low  = 0.02425;
  const double p_high = 1.0 - p_low;
  double q, r, z, e, u;

  if (CS_ISNAN(p))
    return p;
  if (p < 0.0 || p > 1.0)
    return log(-1.0); /* NaN */
  if (p == 0.0)
    return log(0.0);  /* -Inf */
  if (p == 1.0)
    return -log(0.0); /* +Inf */

  if (p < p_low) {
    q = sqrt(-2.0 * log(p));
    z = (((((c1 * q + c2) * q + c3) * q + c4) * q + c5) * q + c6)
      / ((((d1 * q + d2) * q + d3) * q + d4) * q + 1.0);
  }
  else if (p <= p_high) {
    q = p - 0.5;
    r = q * q;
    z = (((((a1 * r + a2) * r + a3) * r + a4) * r + a5) * r + a6) * q
      / (((((b1 * r + b2) * r + b3) * r + b4) * r + b5) * r + 1.0);
  }
  else {
    q = sqrt(-2.0 * log(1.0 - p));
    z = -(((((c1 * q + c2) * q + c3) * q + c4) * q + c5) * q + c6)
       / ((((d1 * q + d2) * q + d3) * q + d4) * q + 1.0);
  }

  /* One Halley refinement step for full IEEE-754 double precision */
  if (p < 0.25)
    e = 0.5 * cs_erfc_impl(-z / M_SQRT2) - p;
  else if (p > 0.75)
    e = (1.0 - p) - 0.5 * cs_erfc_impl(z / M_SQRT2);
  else
    e = 0.5 * cs_approx_erf(z / M_SQRT2) - (p - 0.5);

  u = e * CS_SQRT2PI * exp(0.5 * z * z);
  if (CS_ISFINITE(u)) {
    double denom = 1.0 + 0.5 * z * u;
    if (denom != 0.0)
      z -= u / denom;
  }

  return z;
}

double
cs_approx_erf_inv(double x)
{
  double z;

  if (CS_ISNAN(x))
    return x;
  if (x <= -1.0 || x >= 1.0) {
    if (x == 1.0)
      return -log(0.0);
    if (x == -1.0)
      return log(0.0);
    return log(-1.0);
  }
  if (x == 0.0)
    return 0.0;

  if (x > 0.0)
    z = -cs_norm_ppf(0.5 * (1.0 - x)) / M_SQRT2;
  else
    z = cs_norm_ppf(0.5 * (1.0 + x)) / M_SQRT2;

  /* Halley step directly on erf(z) - x avoids 1 - x cancellation near 0 */
  if (fabs(x) < 0.5) {
    double e = cs_approx_erf(z) - x;
    double u = e * CS_SQRTPI_2 * exp(z * z);
    if (CS_ISFINITE(u)) {
      double denom = 1.0 + z * u;
      if (denom != 0.0)
        z -= u / denom;
    }
  }

  return z;
}

double
cs_alpha_to_nsigma(double alpha)
{
  if (CS_ISNAN(alpha))
    return alpha;
  if (alpha > 0.0 && alpha < 2.0)
    return -cs_norm_ppf(0.5 * alpha);
  if (alpha == 0.0)
    return -log(0.0);
  if (alpha == 2.0)
    return log(0.0);
  return log(-1.0);
}

double
cs_nsigma_to_alpha(double nsigma)
{
  return cs_erfc_impl(nsigma / M_SQRT2);
}

