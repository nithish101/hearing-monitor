#!/usr/bin/perl
# stalled_output.pl - check that a stop signal still works when whatever
# reads the program's output has stopped reading (a paused `| less`, a
# stalled SSH session)
#
# Usage: tests/stalled_output.pl LIMIT_MS PROGRAM
#
# Shrinks the pipe to one page and never reads it, so the dashboard's
# writes soon block, then sends SIGINT and expects a clean exit (status
# 0) within LIMIT_MS.  Linux only: elsewhere a pipe cannot be shrunk, and
# filling a full-size one would take a minute, so the check is skipped.

use strict;
use warnings;
use POSIX ();
use Time::HiRes qw(time sleep);

my ($limit_ms, $bin) = @ARGV;
die "usage: $0 LIMIT_MS PROGRAM\n" unless defined $bin;

my $F_SETPIPE_SZ = 1031;            # from <linux/fcntl.h>
pipe(my $reader, my $writer) or die "pipe: $!\n";
unless ($^O eq 'linux' && fcntl($writer, $F_SETPIPE_SZ, 4096)) {
    print "stalled output: skipped (cannot shrink a pipe on $^O)\n";
    exit 0;
}

my $pid = fork() // die "fork: $!\n";
if ($pid == 0) {
    close($reader);
    $SIG{PIPE} = 'DEFAULT';
    open(STDOUT, '>&', $writer) or POSIX::_exit(127);
    open(STDERR, '>', '/dev/null') or POSIX::_exit(127);
    exec($bin) or POSIX::_exit(127);
}
close($writer);

# About 1.3 KB per frame: a few frames fill one page, then writes block
sleep(6);
if (waitpid($pid, POSIX::WNOHANG()) == $pid) {
    print "stalled output: the program exited before the signal was sent\n";
    exit 1;
}

my $start = time();
kill('INT', $pid);
my $done = eval {
    local $SIG{ALRM} = sub { die "timeout\n" };
    alarm(3);
    waitpid($pid, 0);
    alarm(0);
    1;
};
my $code = $?;
my $ms = int((time() - $start) * 1000);
unless ($done) {
    kill('KILL', $pid);
    waitpid($pid, 0);
    print "stalled output: still running 3 s after SIGINT, killed\n";
    exit 1;
}
if (POSIX::WIFSIGNALED($code)) {
    printf "stalled output: killed by signal %d\n", POSIX::WTERMSIG($code);
    exit 1;
}
my $status = POSIX::WEXITSTATUS($code);
if ($status != 0) {
    print "stalled output: exit status $status, expected 0\n";
    exit 1;
}
if ($ms > $limit_ms) {
    print "stalled output: took $ms ms to stop, limit $limit_ms ms\n";
    exit 1;
}
print "stalled output: stopped cleanly in $ms ms\n";
exit 0;
