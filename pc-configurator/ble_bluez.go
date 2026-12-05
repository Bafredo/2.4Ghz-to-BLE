package main

import (
	"encoding/json"
	"errors"
	"fmt"
	"strings"
	"sync"
	"time"

	"github.com/godbus/dbus/v5"
)

const (
	cfgServiceUUID = "7b3e0001-8c4a-4b1e-9d2f-4b9a8e1c0001"
	cfgStateUUID   = "7b3e0002-8c4a-4b1e-9d2f-4b9a8e1c0001"
	cfgCmdUUID     = "7b3e0003-8c4a-4b1e-9d2f-4b9a8e1c0001"
	cfgReplyUUID   = "7b3e0004-8c4a-4b1e-9d2f-4b9a8e1c0001"
)

type MouseState struct {
	Locked        bool    `json:"locked"`
	SensorID      string  `json:"id"`
	Squal         uint8   `json:"squal"`
	InvertX       int     `json:"ix"`
	InvertY       int     `json:"iy"`
	SwapXY        int     `json:"sw"`
	InvertWheel   int     `json:"iw"`
	MotionScale   float64 `json:"sc"`
	CpiIndex      uint8   `json:"cpi"`
	WheelDiv      uint8   `json:"wd"`
	PollMs        uint8   `json:"pm"`
	BleIntervalMs uint8   `json:"bm"`
	NoSleep       int     `json:"ns"`
}

type MouseStatus struct {
	Found     bool       `json:"found"`
	Connected bool       `json:"connected"`
	GattReady bool       `json:"gattReady"`
	Name      string     `json:"name"`
	Address   string     `json:"address"`
	State     MouseState `json:"state"`
	Error     string     `json:"error"`
}

type CommandResult struct {
	Ok     bool        `json:"ok"`
	Reply  string      `json:"reply"`
	Status MouseStatus `json:"status"`
}

type BluezMouseClient struct {
	mu   sync.Mutex
	conn *dbus.Conn
}

func NewBluezMouseClient() *BluezMouseClient {
	return &BluezMouseClient{}
}

func (c *BluezMouseClient) ensureConn() (*dbus.Conn, error) {
	if c.conn != nil {
		return c.conn, nil
	}
	conn, err := dbus.SystemBus()
	if err != nil {
		return nil, fmt.Errorf("connect system dbus: %w", err)
	}
	c.conn = conn
	return c.conn, nil
}

type managedObjects map[dbus.ObjectPath]map[string]map[string]dbus.Variant

func (c *BluezMouseClient) getManagedObjects() (managedObjects, error) {
	conn, err := c.ensureConn()
	if err != nil {
		return nil, err
	}
	var objs managedObjects
	obj := conn.Object("org.bluez", "/")
	if err := obj.Call("org.freedesktop.DBus.ObjectManager.GetManagedObjects", 0).Store(&objs); err != nil {
		return nil, fmt.Errorf("bluez GetManagedObjects: %w", err)
	}
	return objs, nil
}

func (c *BluezMouseClient) locateDevice(objs managedObjects) (dbus.ObjectPath, map[string]dbus.Variant, bool) {
	for path, ifaces := range objs {
		devProps, ok := ifaces["org.bluez.Device1"]
		if !ok {
			continue
		}
		if uuidsVar, has := devProps["UUIDs"]; has {
			if uuids, ok := uuidsVar.Value().([]string); ok {
				for _, u := range uuids {
					if strings.EqualFold(u, cfgServiceUUID) {
						return path, devProps, true
					}
				}
			}
		}
		if nameVar, has := devProps["Name"]; has {
			if name, ok := nameVar.Value().(string); ok && name == "KA9 BLE Mouse" {
				return path, devProps, true
			}
		}
	}
	return "", nil, false
}

func (c *BluezMouseClient) findCharPaths(objs managedObjects, devPath dbus.ObjectPath) (statePath, cmdPath, replyPath dbus.ObjectPath) {
	prefix := string(devPath) + "/"
	for path, ifaces := range objs {
		if !strings.HasPrefix(string(path), prefix) {
			continue
		}
		chProps, ok := ifaces["org.bluez.GattCharacteristic1"]
		if !ok {
			continue
		}
		uuidVar, has := chProps["UUID"]
		if !has {
			continue
		}
		uuidStr, _ := uuidVar.Value().(string)
		switch strings.ToLower(uuidStr) {
		case cfgStateUUID:
			statePath = path
		case cfgCmdUUID:
			cmdPath = path
		case cfgReplyUUID:
			replyPath = path
		}
	}
	return
}

func (c *BluezMouseClient) readChar(path dbus.ObjectPath) ([]byte, error) {
	conn, err := c.ensureConn()
	if err != nil {
		return nil, err
	}
	var out []byte
	opts := map[string]dbus.Variant{}
	if err := conn.Object("org.bluez", path).Call("org.bluez.GattCharacteristic1.ReadValue", 0, opts).Store(&out); err != nil {
		return nil, err
	}
	return out, nil
}

func (c *BluezMouseClient) writeChar(path dbus.ObjectPath, payload []byte) error {
	conn, err := c.ensureConn()
	if err != nil {
		return err
	}
	opts := map[string]dbus.Variant{
		"type": dbus.MakeVariant("request"),
	}
	return conn.Object("org.bluez", path).Call("org.bluez.GattCharacteristic1.WriteValue", 0, payload, opts).Err
}

func (c *BluezMouseClient) Status() MouseStatus {
	c.mu.Lock()
	defer c.mu.Unlock()
	return c.statusLocked()
}

func (c *BluezMouseClient) statusLocked() MouseStatus {
	objs, err := c.getManagedObjects()
	if err != nil {
		return MouseStatus{Error: err.Error()}
	}
	devPath, devProps, found := c.locateDevice(objs)
	if !found {
		return MouseStatus{
			Found: false,
			Error: "KA9 BLE Mouse not found in BlueZ (pair it in Bluetooth settings first)",
		}
	}

	st := MouseStatus{Found: true}
	if v, ok := devProps["Name"]; ok {
		st.Name, _ = v.Value().(string)
	}
	if v, ok := devProps["Address"]; ok {
		st.Address, _ = v.Value().(string)
	}
	if v, ok := devProps["Connected"]; ok {
		st.Connected, _ = v.Value().(bool)
	}
	if !st.Connected {
		st.Error = "Mouse is paired but disconnected"
		return st
	}

	statePath, cmdPath, replyPath := c.findCharPaths(objs, devPath)
	if statePath == "" || cmdPath == "" || replyPath == "" {
		st.Error = "KA9 Config GATT service not discovered yet (try reconnecting)"
		return st
	}
	st.GattReady = true

	raw, err := c.readChar(statePath)
	if err != nil {
		st.Error = fmt.Sprintf("Failed to read mouse config: %v", err)
		return st
	}
	if err := json.Unmarshal(raw, &st.State); err != nil {
		st.Error = fmt.Sprintf("Invalid config JSON (%s): %v", string(raw), err)
		return st
	}
	return st
}

func (c *BluezMouseClient) Connect() MouseStatus {
	c.mu.Lock()
	defer c.mu.Unlock()

	objs, err := c.getManagedObjects()
	if err != nil {
		return MouseStatus{Error: err.Error()}
	}
	devPath, devProps, found := c.locateDevice(objs)
	if !found {
		return MouseStatus{Error: "KA9 BLE Mouse not found in BlueZ"}
	}
	connected, _ := devProps["Connected"].Value().(bool)
	if !connected {
		conn, err := c.ensureConn()
		if err != nil {
			return MouseStatus{Found: true, Error: err.Error()}
		}
		if err := conn.Object("org.bluez", devPath).Call("org.bluez.Device1.Connect", 0).Err; err != nil {
			return MouseStatus{Found: true, Error: fmt.Sprintf("BLE connect failed: %v", err)}
		}
		time.Sleep(800 * time.Millisecond)
	}
	return c.statusLocked()
}

func (c *BluezMouseClient) SendCommand(cmd string) CommandResult {
	c.mu.Lock()
	defer c.mu.Unlock()

	objs, err := c.getManagedObjects()
	if err != nil {
		return CommandResult{Ok: false, Reply: err.Error(), Status: MouseStatus{Error: err.Error()}}
	}
	devPath, devProps, found := c.locateDevice(objs)
	if !found {
		msg := "KA9 BLE Mouse not found in BlueZ"
		return CommandResult{Ok: false, Reply: msg, Status: MouseStatus{Error: msg}}
	}
	connected, _ := devProps["Connected"].Value().(bool)
	if !connected {
		msg := "Mouse is disconnected"
		return CommandResult{Ok: false, Reply: msg, Status: MouseStatus{Found: true, Error: msg}}
	}

	_, cmdPath, replyPath := c.findCharPaths(objs, devPath)
	if cmdPath == "" || replyPath == "" {
		msg := "KA9 Config GATT characteristics unavailable"
		return CommandResult{Ok: false, Reply: msg, Status: c.statusLocked()}
	}

	if err := c.writeChar(cmdPath, []byte(cmd)); err != nil {
		msg := fmt.Sprintf("GATT write failed: %v", err)
		return CommandResult{Ok: false, Reply: msg, Status: c.statusLocked()}
	}

	time.Sleep(160 * time.Millisecond)

	replyBytes, err := c.readChar(replyPath)
	reply := "OK"
	if err != nil {
		reply = fmt.Sprintf("ERR:READ_REPLY:%v", err)
	} else {
		reply = strings.TrimSpace(string(replyBytes))
	}

	st := c.statusLocked()
	ok := strings.HasPrefix(reply, "OK:") && !errors.Is(err, errors.New(""))
	return CommandResult{
		Ok:     ok,
		Reply:  reply,
		Status: st,
	}
}
