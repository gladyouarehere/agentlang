let counter = al_event_open();
assert al_event_add(counter, 7) == 0;
assert al_event_take(counter) == 7;
assert al_event_close(counter);
println("event count: 7");
