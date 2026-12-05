package main

import (
	"testing"
)

func TestBluezClientLiveConfig(t *testing.T) {
	client := NewBluezMouseClient()
	st := client.Status()
	if !st.Found || !st.Connected || !st.GattReady {
		t.Skipf("KA9 BLE Mouse not connected/GATT-ready: %+v", st)
	}
	t.Logf("Initial status: %+v", st)

	refRes := client.SendCommand("REFRESH")
	if !refRes.Ok || refRes.Reply != "OK:REFRESHED" {
		t.Fatalf("expected OK:REFRESHED, got %+v", refRes)
	}

	setRes := client.SendCommand("SET sc=1.00")
	if !setRes.Ok || setRes.Reply != "OK:SAVED" {
		t.Fatalf("expected OK:SAVED, got %+v", setRes)
	}
}
