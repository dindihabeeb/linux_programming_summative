#!/bin/sh
# Builds the system and runs every test scenario of Part D. The terminal
# output of each client and the server logs are saved in results/.
# Run on GNU/Linux from the question5 folder (takes about 1 minute).
#
#   results/01 ... 10_*.txt   client terminals, one file per scenario
#   results/server_main.txt   server log of scenarios 1-9
#   results/race_*.txt        simultaneous registrations (with and
#                             without the lock), repeated last-seat race
#   results/server_end.txt    idle timeout, Ctrl-C shutdown, restart
set -e

make
rm -rf results registrations.csv server.log
mkdir -p results
PORT=9090

start_server()	# start_server <log file> [server options]
{
	log=$1
	shift
	./server -p $PORT "$@" > "$log" 2>&1 &
	SERVER=$!
	sleep 0.5
}

stop_server()	# Ctrl-C (SIGINT) to the server, then wait for it
{
	kill -INT $SERVER
	wait $SERVER || true
}

client()	# client <result file> <keyboard lines...>
{
	out=$1
	shift
	printf '%s\n' "$@" | ./client 127.0.0.1 $PORT >> "$out" 2>&1 || true
	echo >> "$out"
}

header()
{
	echo "=================================================================" >> "$1"
	echo "$2" >> "$1"
	echo "=================================================================" >> "$1"
}

start_server results/server_main.txt

# 1, 3, 4: successful login, list of events, successful registration
r=results/01_auth_list_register.txt
header $r "Student S1001 logs in, sees the events, registers for 101"
client $r S1001 2 101 3 4

# 2: unsuccessful authentication (3 wrong IDs, then the server disconnects)
r=results/02_auth_failure.txt
header $r "Unknown ID, then a correct one"
client $r X9999 S1002 4
header $r "Three unknown IDs: the server closes the connection"
client $r BAD1 BAD2 BAD3 S1002

# 5: event full. 102 has 4 places: S1002-S1005 fill it, S1006 is refused
r=results/05_event_full.txt
for s in S1002 S1003 S1004 S1005
do
	header $r "$s registers for 102 (capacity 4)"
	client $r $s 2 102 4
done
header $r "S1006 tries 102, which is now full"
client $r S1006 2 102 1 4

# 6: duplicate registration (S1001 registered for 101 in scenario 1)
r=results/06_duplicate.txt
header $r "S1001 logs in again and tries to register for 101 a second time"
client $r S1001 2 101 3 4

# 7: at least five simultaneous connections. Each client logs in, stays
# connected 3 seconds, then lists the events and exits.
r=results/07_simultaneous_clients.txt
header $r "Six clients connected at the same time (S1007-S1012)"
pids=""
for s in S1007 S1008 S1009 S1010 S1011 S1012
do
	( echo $s; sleep 3; echo 1; echo 4 ) | ./client 127.0.0.1 $PORT > /tmp/c_$s.txt 2>&1 &
	pids="$pids $!"
done
sleep 1.5
echo "--- server log while the six sessions are open:" >> $r
grep 'Connected clients: 6' results/server_main.txt | tail -n 1 >> $r || true
for p in $pids; do wait $p || true; done
for s in S1007 S1008 S1009 S1010 S1011 S1012
do
	echo "--- client $s" >> $r
	cat /tmp/c_$s.txt >> $r
	rm -f /tmp/c_$s.txt
done

# 8: simultaneous registrations. 101 has 1 student; S1002-S1004 make it
# 4/5, then two students race for the last place: exactly one wins.
r=results/08_last_place_race.txt
./race_test 127.0.0.1 $PORT 101 S1002 S1003 S1004 > /dev/null
header $r "Two students register for the LAST place of 101 at the same moment"
./race_test 127.0.0.1 $PORT 101 S1005 S1006 >> $r
header $r "Ten students register for 103 (6 places) at the same moment"
./race_test 127.0.0.1 $PORT 103 S1001 S1002 S1003 S1004 S1005 S1006 S1007 S1008 S1009 S1010 >> $r

# 9: a client that disappears without QUIT (process killed)
r=results/09_unexpected_disconnect.txt
header $r "S1011 logs in, then its client process is killed (kill -9)"
( echo S1011; sleep 10 ) | ./client 127.0.0.1 $PORT >> $r 2>&1 &
CLIENT=$!
sleep 1
kill -9 $CLIENT
echo "[client process $CLIENT killed with SIGKILL]" >> $r
sleep 0.5
echo "--- server log:" >> $r
grep -A1 'S1011 disconnected' results/server_main.txt >> $r
header $r "The server still serves other clients afterwards"
client $r S1012 1 4

stop_server
cp registrations.csv results/registrations.csv

# Race evidence with an artificial 200 ms delay inside the registration
# (a slow database). Correct server: still exactly 6 of 10 succeed.
# server_unsafe (built without the event mutex): over-registration.
for build in server server_unsafe
do
	rm -f registrations.csv
	./$build -p $PORT -d 200 > results/race_${build}_log.txt 2>&1 &
	SERVER=$!
	sleep 0.5
	r=results/race_$build.txt
	header $r "$build -d 200: 10 students, event 103 has 6 places"
	./race_test 127.0.0.1 $PORT 103 S1001 S1002 S1003 S1004 S1005 S1006 S1007 S1008 S1009 S1010 >> $r
	stop_server
done

# The last-place race 20 times on a fresh server: always exactly 1 winner
r=results/race_repeat.txt
header $r "Last place of 101, two students at once, 20 fresh runs"
for i in $(seq 1 20)
do
	rm -f registrations.csv
	./server -p $PORT > /dev/null 2>&1 &
	SERVER=$!
	sleep 0.3
	./race_test 127.0.0.1 $PORT 101 S1001 S1002 S1003 S1004 > /dev/null
	out=$(./race_test 127.0.0.1 $PORT 101 S1005 S1006)
	wins=$(echo "$out" | awk '/Successful/ {print $3}')
	count=$(echo "$out" | awk -F'|' '/now reports/ {print $4}' | cut -d' ' -f1)
	echo "run $i: registered for 101 = $count/5, winners of the last place = $wins" >> $r
	stop_server
done
echo "runs with exactly one winner: $(grep -c '= 1$' $r) / 20" >> $r

# 10: idle timeout, graceful server shutdown, registrations restored
rm -f registrations.csv
cp results/registrations.csv registrations.csv
start_server results/server_end.txt -t 3
r=results/10_timeout_shutdown_restart.txt
header $r "Server restarted: the saved registrations are restored (see LIST)"
client $r S1001 3 4
header $r "S1002 logs in and stays idle (server idle timeout: 3 s)"
( echo S1002; sleep 5; echo 1 ) | ./client 127.0.0.1 $PORT >> $r 2>&1 || true
header $r "S1003 is connected when the server is stopped with Ctrl-C"
( echo S1003; sleep 2 ) | ./client 127.0.0.1 $PORT >> $r 2>&1 &
CLIENT=$!
sleep 1
stop_server
wait $CLIENT || true

# Data-race check: the server under valgrind's helgrind while 10 clients
# register at the same moment (helgrind reports unprotected accesses)
rm -f registrations.csv
valgrind --tool=helgrind ./server -p $PORT > /dev/null 2> results/helgrind.txt &
SERVER=$!
sleep 3
./race_test 127.0.0.1 $PORT 103 S1001 S1002 S1003 S1004 S1005 S1006 S1007 S1008 S1009 S1010 > /dev/null
stop_server
echo "helgrind: $(grep 'ERROR SUMMARY' results/helgrind.txt)"

rm -f registrations.csv server.log
ls results
