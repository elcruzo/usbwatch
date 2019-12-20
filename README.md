# usbwatch

usb device monitor for macos

monitors usb connect/disconnect events and runs custom actions.

## build

```
make
```

## install

```
sudo make install
```

## usage

```
./usbwatch -l              # list connected devices
./usbwatch                 # watch events
./usbwatch -c config.txt   # use custom config
./usbwatch -q              # quiet mode
./usbwatch -d              # debug mode
```

## config format

```
# comment
[vendor_id:product_id]
on_connect=command
on_disconnect=command

# wildcard matches all devices
[*]
on_connect=echo "${DEVICE} connected"
```

variables: `${DEVICE}`, `${VID}`, `${PID}`
