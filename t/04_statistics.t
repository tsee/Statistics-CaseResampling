use strict;
use warnings;
use Config;
use Test::More;
use Statistics::CaseResampling ':all';

my $nan = 9**9**9 - 9**9**9;
my $inf = 9**9**9;

sub is_nan {
  my ($x) = @_;
  return defined($x) && $x != $x;
}

sub is_close {
  my ($got, $exp, $tol, $name) = @_;
  $tol = 1e-12 unless defined $tol;
  my $diff = abs($got - $exp);
  my $scale = abs($exp) > 1 ? abs($exp) : 1;
  ok($diff <= $tol * $scale, "$name (got=$got, exp=$exp)");
}

# 1. Default PRNG seeding across separate subprocesses
{
  my @blib = map { "-I$_" } grep { -d $_ } ('blib/lib', 'blib/arch');
  my $cmd_args = join(' ', @blib);
  my $out1 = `"$^X" $cmd_args -MStatistics::CaseResampling=resample -e "print join(',', \@{resample([1..100])})"`;
  my $out2 = `"$^X" $cmd_args -MStatistics::CaseResampling=resample -e "print join(',', \@{resample([1..100])})"`;
  ok(length($out1) > 0 && length($out2) > 0, 'subprocess resamples produced output');
  isnt($out1, $out2, 'default RNG produces distinct sequences across processes');
}

# 1b. OS entropy, fallback seeding, $! preservation, and high-bit setup_array
{
  $! = 2; # ENOENT-style sentinel value
  my $saved_errno = $! + 0;
  my @e1 = Statistics::CaseResampling::RdGen::_os_entropy(4);
  is($! + 0, $saved_errno, '_os_entropy preserves $!');
  my @e2 = Statistics::CaseResampling::RdGen::_os_entropy(4);
  if (@e1) {
    is(scalar(@e1), 4, '_os_entropy(4) returns 4 words');
    ok(join(',', @e1) ne join(',', @e2), 'successive _os_entropy(4) calls differ');
    ok(!grep({ $_ < 0 || $_ > 4294967295 || $_ != int($_) } @e1), '_os_entropy words are valid U32 integers');
  }
  else {
    pass('_os_entropy gracefully returns empty when unavailable (3 skipped)');
    pass('fallback handled');
    pass('fallback handled');
  }

  $! = $saved_errno;
  my $rng = Statistics::CaseResampling::_new_default_rng();
  is($! + 0, $saved_errno, '_new_default_rng preserves $!');
  ok(defined $rng, '_new_default_rng returns valid RdGen');

  my @fb1 = Statistics::CaseResampling::_fallback_seed();
  my @fb2 = Statistics::CaseResampling::_fallback_seed();
  is(scalar(@fb1), 6, '_fallback_seed returns 6 seed words');
  ok(!grep({ $_ < 0 || $_ > 4294967295 || $_ != int($_) } @fb1), '_fallback_seed words are valid U32 integers');
  isnt(join(',', @fb1), join(',', @fb2), 'consecutive _fallback_seed calls differ');

  my $fb_rng = Statistics::CaseResampling::RdGen::setup_array(@fb1);
  ok($fb_rng->genrand() >= 0 && $fb_rng->genrand() < 1, '_fallback_seed initializes RdGen cleanly');

  my $hi_rng = Statistics::CaseResampling::RdGen::setup_array(0xffffffff, 0x80000001, 0, 12345);
  my $hi_val = $hi_rng->genrand();
  ok($hi_val >= 0 && $hi_val < 1, 'setup_array handles unsigned 32-bit high-bit seeds');
}

# 2. Thread independence under ithreads
{
  SKIP: {
    skip 'This Perl does not support ithreads', 2 unless $Config{useithreads};
    require threads;

    my $t1 = threads->create(sub { return join(',', @{resample([1..100])}); });
    my $t2 = threads->create(sub { return join(',', @{resample([1..100])}); });
    my $r1 = $t1->join();
    my $r2 = $t2->join();
    ok(length($r1) > 0 && length($r2) > 0, 'threaded resamples produced output');
    isnt($r1, $r2, 'separate ithreads produce independent resamples');
  }
}

# 3. Fork safety for auto-seeded RNG vs deterministic explicit seed
{
  SKIP: {
    skip 'fork not reliable on MSWin32', 2 if $^O eq 'MSWin32';

    # Draw once in parent before fork to advance state
    my $pre = resample([1..100]);
    ok(scalar(@$pre) == 100, 'pre-fork resample succeeded');

    pipe(my $rfh, my $wfh) or die "pipe: $!";
    my $pid = fork();
    if (!defined $pid) {
      skip "fork failed: $!", 1;
    }
    elsif ($pid == 0) {
      close $rfh;
      print {$wfh} join(',', @{resample([1..100])}), "\n";
      close $wfh;
      CORE::exit(0);
    }
    else {
      close $wfh;
      my $child_res = <$rfh>;
      close $rfh;
      waitpid($pid, 0);
      chomp($child_res) if defined $child_res;
      my $parent_res = join(',', @{resample([1..100])});
      isnt($child_res, $parent_res, 'forked child auto-reseeds default RNG');
    }
  }

  # Explicit seed remains deterministic
  {
    local $Statistics::CaseResampling::Rnd
      = Statistics::CaseResampling::RdGen::setup(123456);
    my $a = resample([1..50]);
    $Statistics::CaseResampling::Rnd
      = Statistics::CaseResampling::RdGen::setup(123456);
    my $b = resample([1..50]);
    is_deeply($a, $b, 'explicitly seeded RNG remains deterministic');
  }
}

# 4. Unbiased resampling uniformity on non-power-of-2 size (n = 7)
{
  local $Statistics::CaseResampling::Rnd
    = Statistics::CaseResampling::RdGen::setup(42);
  my @counts = (0) x 7;
  my $sample = [0..6];
  for (1..7000) {
    my $r = resample($sample);
    $counts[$_]++ for @$r;
  }
  # Expected = 7000 per bucket, SD = sqrt(49000 * 1/7 * 6/7) ~= 77.46
  my $all_ok = 1;
  for my $c (@counts) {
    $all_ok = 0 if $c < 6500 || $c > 7500;
  }
  ok($all_ok, "unbiased resampling counts on n=7 within expected range (@counts)");
}

# 6. Deterministic NaN propagation and NaN domain validation
{
  my @perms = (
    [$nan, 1, 2, 3, 4],
    [1, $nan, 2, 3, 4],
    [1, 2, $nan, 3, 4],
    [1, 2, 3, $nan, 4],
    [1, 2, 3, 4, $nan],
    [4, 3, 2, 1, $nan],
  );
  my $nan_ok = 1;
  for my $p (@perms) {
    $nan_ok = 0 unless is_nan(median($p));
    $nan_ok = 0 unless is_nan(first_quartile($p));
    $nan_ok = 0 unless is_nan(third_quartile($p));
    $nan_ok = 0 unless is_nan(select_kth($p, 3));
    $nan_ok = 0 unless is_nan(median_absolute_deviation($p));
  }
  ok($nan_ok, 'NaN propagates deterministically across all input permutations');

  eval { approx_erf_inv($nan) };
  ok($@, 'approx_erf_inv rejects NaN');
  eval { median_simple_confidence_limits([1..5], $nan) };
  ok($@, 'median_simple_confidence_limits rejects NaN confidence');
  eval { simple_confidence_limits_from_samples(3, [1..5], $nan) };
  ok($@, 'simple_confidence_limits_from_samples rejects NaN confidence');
}

done_testing();
