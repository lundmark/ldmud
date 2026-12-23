#! /bin/sh

logfile=$1
signals=$(grep -c "Received profiling signal" "$logfile")
before_count=$(grep -c "'long_timer_before_sampling'" "$logfile")
during_count=$(grep -c "'long_timer_during_sampling'" "$logfile")
after_count=$(grep -c "'long_timer_after_sampling'" "$logfile")
before=$(grep -n "'long_timer_before_sampling'" "$logfile" | sed -n '1s/:.*//p')
during=$(grep -n "'long_timer_during_sampling'" "$logfile" | sed -n '1s/:.*//p')
after=$(grep -n "'long_timer_after_sampling'" "$logfile" | sed -n '1s/:.*//p')

if [ "$signals" -ne 3 ] \
   || [ "$before_count" -ne 1 ] || [ "$during_count" -ne 1 ] \
   || [ "$after_count" -ne 1 ] \
   || [ -z "$before" ] || [ -z "$during" ] || [ -z "$after" ] \
   || [ "$before" -ge "$during" ] || [ "$during" -ge "$after" ]
then
    echo "Expected one ordered long-execution trace before, during and after sampling." >&2
    exit 1
fi
