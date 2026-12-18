#!/usr/bin/perl
# closed_output.pl - check that the program stops cleanly when whatever
# reads its output goes away, as with `hearing_monitor | head`
#
# Usage: tests/closed_output.pl PROGRAM
#
# Reads the first byte of the program's output, closes the pipe and
# expects the program to notice at its next frame and exit with status 0,
# with its summary and "Output closed" on stderr, not to die of SIGPIPE.

use strict;
use warnings;
use POSIX ();
use File::Temp qw(tempfile);

my ($bin) = @ARGV;
die "usage: $0 PROGRAM\n" unless defined $bin;

my ($err_fh, $err_path) = tempfile(UNLINK => 1);
pipe(my $reader, my $writer) or die "pipe: $!\n";

my $pid = fork() // die "fork: $!\n";
if ($pid == 0) {
    close($reader);
    $SIG{PIPE} = 'DEFAULT';     # test the program's own handling, not ours
    open(STDOUT, '>&', $writer) or POSIX::_exit(127);
    open(STDERR, '>&', $err_fh) or POSIX::_exit(127);
    exec($bin) or POSIX::_exit(127);
}
close($writer);

my $byte;
my $got = 0;
my $done = eval {
    local $SIG{ALRM} = sub { die "timeout\n" };
    alarm(5);
    $got = sysread($reader, $byte, 1);
    close($reader);
    waitpid($pid, 0);
    alarm(0);
    1;
};
my $code = $?;
unless ($done) {
    kill('KILL', $pid);
    waitpid($pid, 0);
    print "closed output: still running after 5 s, killed\n";
    exit 1;
}
unless ($got) {
    print "closed output: the program wrote nothing\n";
    exit 1;
}

open(my $in, '<', $err_path) or die "cannot read stderr: $!\n";
my $stderr = do { local $/; <$in> };

if (POSIX::WIFSIGNALED($code)) {
    printf "closed output: killed by signal %d\n", POSIX::WTERMSIG($code);
    exit 1;
}
my $status = POSIX::WEXITSTATUS($code);
if ($status != 0) {
    print "closed output: exit status $status, expected 0\n";
    exit 1;
}
if ($stderr !~ /Output closed/) {
    print "closed output: no \"Output closed\" message\n";
    exit 1;
}
if ($stderr !~ /Final noise dose|No readings were taken/) {
    print "closed output: no summary on stderr\n";
    exit 1;
}
print "closed output: stopped cleanly\n";
exit 0;
