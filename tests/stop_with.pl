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
# Passes (exit 0) when the program exits with status 0 within LIMIT_MS,
# prints its summary and prints no "Still stopping" hint, which signals
# sent together must not trigger.  A program that has not exited 2 s
# after the signals is killed and reported.  On any failure the last
# lines of the program's output are printed too, to show why.

use strict;
use warnings;
use POSIX ();
use File::Temp qw(tempfile);
use Time::HiRes qw(time sleep);

my ($limit_ms, $name, $bin, @signals) = @ARGV;
die "usage: $0 LIMIT_MS NAME PROGRAM SIGNAL...\n" unless @signals;

my ($out_fh, $out_path) = tempfile(UNLINK => 1);

# Print a failure with the end of the program's output, then fail
sub fail {
    my ($message) = @_;
    print "$name: $message\n";
    if (open(my $in, '<', $out_path)) {
        my @lines = <$in>;
        @lines = @lines[-5 .. -1] if @lines > 5;
        for (@lines) {
            s/\e\[[0-9;?]*[A-Za-z]//g;        # drop colour codes
            $_ .= "\n" unless /\n\z/;
            print "    | $_";
        }
    }
    exit 1;
}

my $pid = fork() // die "$name: fork failed: $!\n";
if ($pid == 0) {
    open(STDOUT, '>&', $out_fh) or POSIX::_exit(127);
    open(STDERR, '>&', $out_fh) or POSIX::_exit(127);
    exec($bin) or POSIX::_exit(127);
}

sleep(1.2 + rand(1.0));

if (waitpid($pid, POSIX::WNOHANG()) == $pid) {
    fail(sprintf("the program exited before the signal was sent (status %d)",
                 POSIX::WIFEXITED($?) ? POSIX::WEXITSTATUS($?) : -1));
}

my $start = time();
for my $sig (@signals) {
    unless (kill($sig, $pid)) {
        kill('KILL', $pid);
        waitpid($pid, 0);
        fail("could not send SIG$sig");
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
    fail("still running 2 s after the signal, killed");
}

open(my $in, '<', $out_path) or die "$name: cannot read the output: $!\n";
my $output = do { local $/; <$in> };

fail(sprintf("killed by signal %d", POSIX::WTERMSIG($code))) if POSIX::WIFSIGNALED($code);
my $status = POSIX::WEXITSTATUS($code);
fail("exit status $status, expected 0") if $status != 0;
fail("no summary printed") if $output !~ /Final noise dose/;
fail("printed the \"Still stopping\" hint for signals sent together")
    if $output =~ /Still stopping/;
fail("took $ms ms to stop, limit $limit_ms ms") if $ms > $limit_ms;
print "$name: stopped cleanly in $ms ms\n";
exit 0;
