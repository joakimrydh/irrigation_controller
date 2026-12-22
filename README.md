# Irrigation controller

Irrigation controller for automated garden watering. Controls ON time for 8
zones/relays (expandable).

Based on an ESP8266 and controlled via MQTT or physical buttons on the box. The watering
needs are not controlled in this project but needs to be calculated using external
sensors and logic. We use manual watering through Home Assistant.

## Hardware

The hardware consists of en ESP8266 together with a 8ch relay board controlled with a
74HC595 shift register. 8 SPST buttons + LEDs + 1 status LED.

As the ESP8266 does not have enough GPIOs, the buttons and LEDs are connected using
charlieplexing.

![Project hardware](./docs/irrigation_controller.jpg)

Typical garden water valves are driven using 24V AC, so a bridge rectifier + step-down
converter is used to power the ESP and relay board. The valves are connected using
normal CAT5 ethernet cable which gives room for 7 valves + common. (Channel 8 is not
used in our setup.)

## Control

The Home Assistant "control panel":

![Control panel](./docs/irrigation_panel.png)

It is implemented using basic mqtt entities, look in [control_panel/](.control_panel/)
to see parts of the control panel above.

## Usage

The water can be controlled from both the HA control panel and locally using the buttons
on the enclosure. The control panel is mostly for automated watering and monitoring
while the buttons are used for manual spot watering or turning off a running schedule.
(Or controlling a sprinkler for the kids to play in during the summer)

Only one zone is active at a time to ensure that each zone behaves as calculated.
If multiple zones are on at the same time, the water pressure will drop which affects
the throw range and volume of the active sprinklers.

There is a 2s overlap when switchng zones to reduce the stress on the pipes.

### Control panel

Clicking the  <img src="./docs/irrigation_plus.png" alt="plus" height="18" /> for a
zone adds 5 minutes to the zones time. The zone becomes active if no other zones are
active, otherwise it will be placed last in the queue. Clicking again will add another
5 min.

Clicking  <img src="./docs/irrigation_off.png" alt="plus" height="18" /> turns off the
zone and activates the next zone in the queue, if any.

The queue can be paused and resumed using the toggle switch (named "Bevattning" in the
image above.)

The active zone, and the time remaining for all zones, are shown live in the control
panel.

### Local control

A short press on the button for a zone toggles the state of the zone. A long press keeps
the zone active as long as the button is pressed.

Pressing a button always turns off any other active zone and always pauses the queue.

|                | Short press on zone X | Long press on zone X |
|-|-|-|
| Zone X was off | Zone X on for 60 s | Zone X on until button is released |
| Zone X was on  | Zone X turns off | Zone X on until button is released |
| Zone Y was on  | Zone Y turns off<br>Zone X on for 60 s | Zone Y turns off<br>Zone X on until button is released |

The indicator LED blinks when the queue is paused. The queue can be enabled again on the
control panel - there is no way to enable the queue locally.
