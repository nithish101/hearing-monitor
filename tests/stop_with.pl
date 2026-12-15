#!/usr/bin/perl
# stop_with.pl - start the program, send it stop signals and time the stop
#
# Usage: tests/stop_with.pl LIMIT_MS NAME PROGRAM SIGNAL...
#
# Starts PROGRAM with its output in a temporary file, waits a random 1.2
# to 2.2 seconds, sends the signals back to back and waits for it with a
# blocking waitpid.  Sending and timing happen in this one process, so
# the time measured is the program's own and not the cost of starting
# `sleep` or `kill`, which grows quickly on a busy machine.
#
# Passes (exit 0) when the program exits with status 0 within LIMIT_MS
# and prints its summary.  A program that has not exited 2 s after the
# signals is killed and reported.

use strict;
use warnings;
use POSIX ();
use File::Temp qw(tempfile);
use Time::HiRes qw(time sleep);

my ($limit_ms, $name, $bin, @signals) = @ARGV;
die "usage: $0 LIMIT_MS NAME PROGRAM SIGNAL...\n" unless @signals;

my ($out_fh, $out_path) = tempfile(UNLINK => 1);

my $pid = fork() // die "$name: fork failed: $!\n";
if ($pid == 0) {
    open(STDOUT, '>&', $out_fh) or POSIX::_exit(127);
    open(STDERR, '>&', $out_fh) or POSIX::_exit(127);
    exec($bin) or POSIX::_exit(127);
}

sleep(1.2 + rand(1.0));

if (waitpid($pid, POSIX::WNOHANG()) == $pid) {
    print "$name: the program exited before the signal was sent\n";
    exit 1;
}

my $start = time();
for my $sig (@signals) {
    unless (kill($sig, $pid)) {
        print "$name: could not send SIG$sig\n";
        kill('KILL', $pid);
        waitpid($pid, 0);
        exit 1;
    }
}

my $done = eval {
    local $SIG{ALRM} = sub { die "timeout\n" };
    alarm(2);
    waitpid($pid, 0);
    alarm(0);
    1;
};
my $code = $?;
my $ms = int((time() - $start) * 1000);
unless ($done) {
    kill('KILL', $pid);
    waitpid($pid, 0);
    print "$name: still running 2 s after the signal, killed\n";
    exit 1;
}

open(my $in, '<', $out_path) or die "$name: cannot read the output: $!\n";
my $output = do { local $/; <$in> };

if (POSIX::WIFSIGNALED($code)) {
    printf "%s: killed by signal %d\n", $name, POSIX::WTERMSIG($code);
    exit 1;
}
my $status = POSIX::WEXITSTATUS($code);
if ($status != 0) {
    print "$name: exit status $status, expected 0\n";
    exit 1;
}
if ($output !~ /Final noise dose/) {
    print "$name: no summary printed\n";
    exit 1;
}
if ($ms > $limit_ms) {
    print "$name: took $ms ms to stop, limit $limit_ms ms\n";
    exit 1;
}
print "$name: stopped cleanly in $ms ms\n";
exit 0;
