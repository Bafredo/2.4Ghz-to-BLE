export namespace main {
	
	export class MouseState {
	    name: string;
	    id: string;
	    squal: number;
	    ix: number;
	    iy: number;
	    sw: number;
	    iw: number;
	    sc: number;
	    cpi: number;
	    wd: number;
	    pm: number;
	    bm: number;
	    ns: number;
	
	    static createFrom(source: any = {}) {
	        return new MouseState(source);
	    }
	
	    constructor(source: any = {}) {
	        if ('string' === typeof source) source = JSON.parse(source);
	        this.name = source["name"];
	        this.id = source["id"];
	        this.squal = source["squal"];
	        this.ix = source["ix"];
	        this.iy = source["iy"];
	        this.sw = source["sw"];
	        this.iw = source["iw"];
	        this.sc = source["sc"];
	        this.cpi = source["cpi"];
	        this.wd = source["wd"];
	        this.pm = source["pm"];
	        this.bm = source["bm"];
	        this.ns = source["ns"];
	    }
	}
	export class MouseStatus {
	    found: boolean;
	    connected: boolean;
	    gattReady: boolean;
	    name: string;
	    address: string;
	    state: MouseState;
	    error: string;
	
	    static createFrom(source: any = {}) {
	        return new MouseStatus(source);
	    }
	
	    constructor(source: any = {}) {
	        if ('string' === typeof source) source = JSON.parse(source);
	        this.found = source["found"];
	        this.connected = source["connected"];
	        this.gattReady = source["gattReady"];
	        this.name = source["name"];
	        this.address = source["address"];
	        this.state = this.convertValues(source["state"], MouseState);
	        this.error = source["error"];
	    }
	
		convertValues(a: any, classs: any, asMap: boolean = false): any {
		    if (!a) {
		        return a;
		    }
		    if (a.slice && a.map) {
		        return (a as any[]).map(elem => this.convertValues(elem, classs));
		    } else if ("object" === typeof a) {
		        if (asMap) {
		            for (const key of Object.keys(a)) {
		                a[key] = new classs(a[key]);
		            }
		            return a;
		        }
		        return new classs(a);
		    }
		    return a;
		}
	}
	export class CommandResult {
	    ok: boolean;
	    reply: string;
	    status: MouseStatus;
	
	    static createFrom(source: any = {}) {
	        return new CommandResult(source);
	    }
	
	    constructor(source: any = {}) {
	        if ('string' === typeof source) source = JSON.parse(source);
	        this.ok = source["ok"];
	        this.reply = source["reply"];
	        this.status = this.convertValues(source["status"], MouseStatus);
	    }
	
		convertValues(a: any, classs: any, asMap: boolean = false): any {
		    if (!a) {
		        return a;
		    }
		    if (a.slice && a.map) {
		        return (a as any[]).map(elem => this.convertValues(elem, classs));
		    } else if ("object" === typeof a) {
		        if (asMap) {
		            for (const key of Object.keys(a)) {
		                a[key] = new classs(a[key]);
		            }
		            return a;
		        }
		        return new classs(a);
		    }
		    return a;
		}
	}
	
	
	export class SettingsPayload {
	    deviceName: string;
	    invertX: boolean;
	    invertY: boolean;
	    swapXY: boolean;
	    invertWheel: boolean;
	    motionScale: number;
	    cpiIndex: number;
	    wheelDiv: number;
	    pollMs: number;
	    bleIntervalMs: number;
	    noSleep: boolean;
	
	    static createFrom(source: any = {}) {
	        return new SettingsPayload(source);
	    }
	
	    constructor(source: any = {}) {
	        if ('string' === typeof source) source = JSON.parse(source);
	        this.deviceName = source["deviceName"];
	        this.invertX = source["invertX"];
	        this.invertY = source["invertY"];
	        this.swapXY = source["swapXY"];
	        this.invertWheel = source["invertWheel"];
	        this.motionScale = source["motionScale"];
	        this.cpiIndex = source["cpiIndex"];
	        this.wheelDiv = source["wheelDiv"];
	        this.pollMs = source["pollMs"];
	        this.bleIntervalMs = source["bleIntervalMs"];
	        this.noSleep = source["noSleep"];
	    }
	}

}

