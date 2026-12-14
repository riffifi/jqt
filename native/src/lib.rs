use ject_native::HostV1;
use serde_json::{json, Value};
use std::{
    ffi::{c_char, c_int, c_void},
    panic::{catch_unwind, AssertUnwindSafe},
    slice,
    sync::atomic::{AtomicBool, Ordering},
};

type Callback = unsafe extern "C" fn(*mut c_void, *const c_char, usize, *mut *const c_char, *mut usize) -> c_int;
type SaveError = unsafe extern "C" fn(*mut c_void, *const c_char, usize);

extern "C" {
    fn jqt_lock_workspace(path: *const c_char, len: usize, output: SaveError, save_error: SaveError, context: *mut c_void) -> c_int;
    fn jqt_run(spec: *const c_char, spec_len: usize, style: *const c_char, style_len: usize,
               callback: Callback, save_error: SaveError, context: *mut c_void) -> c_int;
}

struct Context {
    host: *const HostV1,
    callback: Option<u64>,
    response: Vec<u8>,
    error: Option<String>,
}

unsafe extern "C" fn event(ctx: *mut c_void, input: *const c_char, len: usize,
                            output: *mut *const c_char, output_len: *mut usize) -> c_int {
    let context = unsafe { &mut *ctx.cast::<Context>() };
    match catch_unwind(AssertUnwindSafe(|| {
        let data = unsafe { slice::from_raw_parts(input.cast::<u8>(), len) };
        let event: Value = serde_json::from_slice(data).map_err(|e| e.to_string())?;
        let result = match context.callback {
            Some(id) => unsafe { ject_native::invoke_callback(context.host, id, vec![event]) }?,
            None => Value::Null,
        };
        let result = if result.is_null() { json!([]) } else { result };
        if !result.is_array() { return Err("event callback must return nil or a patch array".into()); }
        context.response = serde_json::to_vec(&result).map_err(|error| error.to_string())?;
        unsafe {
            *output = context.response.as_ptr().cast();
            *output_len = context.response.len();
        }
        Ok::<(), String>(())
    })) {
        Ok(Ok(())) => 0,
        Ok(Err(error)) => {
            context.error = Some(error);
            1
        }
        Err(_) => {
            context.error = Some("event callback panicked".into());
            1
        }
    }
}

unsafe extern "C" fn save_error(ctx: *mut c_void, data: *const c_char, len: usize) {
    let context = unsafe { &mut *ctx.cast::<Context>() };
    if context.error.is_none() {
        let data = unsafe { slice::from_raw_parts(data.cast::<u8>(), len) };
        context.error = Some(String::from_utf8_lossy(data).into_owned());
    }
}

static RUNNING: AtomicBool = AtomicBool::new(false);
struct Running;
impl Drop for Running {
    fn drop(&mut self) { RUNNING.store(false, Ordering::Release); }
}

fn call(function: &str, args: Vec<Value>, host: *const HostV1) -> Result<Value, String> {
    if function == "lock_workspace" {
        let path = args.first().and_then(Value::as_str).ok_or("lock_workspace requires a path string")?;
        if path.len() > 32768 { return Err("workspace path too long".into()); }
        let mut context = Context { host, callback: None, response: Vec::new(), error: None };
        let status = unsafe {
            jqt_lock_workspace(path.as_ptr().cast(), path.len(), save_error, save_error, (&mut context as *mut Context).cast())
        };
        let result = context.error.ok_or("Qt did not return a workspace path")?;
        return if status == 0 { Ok(Value::String(result)) } else { Err(result) };
    }
    if function != "run" { return Err(format!("unknown JQt function: {function}")); }
    let spec = args.first().filter(|v| v.is_object()).ok_or("run requires a window specification")?;
    let callback = match args.get(1) {
        Some(v) if !v.is_null() => Some(ject_native::callback_id(v).ok_or("on_event must be a callback or nil")?),
        _ => None,
    };
    let style = args.get(2).and_then(Value::as_str).ok_or("stylesheet must be a string")?;
    let spec = serde_json::to_vec(spec).map_err(|e| e.to_string())?;
    if spec.len() > 4_000_000 || style.len() > 4_000_000 { return Err("window specification or stylesheet too large".into()); }
    RUNNING.compare_exchange(false, true, Ordering::AcqRel, Ordering::Acquire)
        .map_err(|_| "qt.run cannot be called inside a running window callback")?;
    let _guard = Running;
    let mut context = Context { host, callback, response: Vec::new(), error: None };
    let status = unsafe {
        jqt_run(spec.as_ptr().cast(), spec.len(), style.as_ptr().cast(), style.len(),
                event, save_error, (&mut context as *mut Context).cast())
    };
    if status == 0 { Ok(Value::Null) } else { Err(context.error.unwrap_or_else(|| "Qt host failed".into())) }
}

ject_native::ject_plugin_v2!("jqt", ["run", "lock_workspace"], call);
