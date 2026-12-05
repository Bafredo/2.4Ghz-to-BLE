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

	if !st.State.Locked {
		res := client.SendCommand("LOCK")
		if !res.Ok {
			t.Fatalf("LOCK failed: %+v", res)
		}
	}

	// Changing settings while locked must be rejected
	lockedRes := client.SendCommand("SET sc=1.50")
	if lockedRes.Ok || lockedRes.Reply != "ERR:LOCKED" {
		t.Fatalf("expected ERR:LOCKED, got %+v", lockedRes)
	}

	// Wrong password must fail
	badRes := client.SendCommand("UNLOCK wrongpass")
	if badRes.Ok || badRes.Reply != "ERR:BAD_PASSWORD" {
		t.Fatalf("expected ERR:BAD_PASSWORD, got %+v", badRes)
	}

	// Default password must unlock
	okRes := client.SendCommand("UNLOCK ka9mouse")
	if !okRes.Ok || okRes.Reply != "OK:UNLOCKED" || okRes.Status.State.Locked {
		t.Fatalf("expected OK:UNLOCKED, got %+v", okRes)
	}

	// Refresh while unlocked
	refRes := client.SendCommand("REFRESH")
	if !refRes.Ok || refRes.Reply != "OK:REFRESHED" {
		t.Fatalf("expected OK:REFRESHED, got %+v", refRes)
	}

	// Re-lock cleanly
	relockRes := client.SendCommand("LOCK")
	if !relockRes.Ok || relockRes.Reply != "OK:LOCKED" || !relockRes.Status.State.Locked {
		t.Fatalf("expected OK:LOCKED, got %+v", relockRes)
	}
}
