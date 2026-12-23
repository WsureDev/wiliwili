package cn.xfangfang.wiliwili;

import android.database.ContentObserver;
import android.content.pm.ApplicationInfo;
import android.graphics.PixelFormat;
import android.os.Bundle;
import android.os.Handler;
import android.provider.Settings;
import android.util.Log;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceView;
import android.view.SurfaceHolder;
import android.widget.RelativeLayout;

import org.libsdl.app.BorealisHandler;
import org.libsdl.app.PlatformUtils;
import org.libsdl.app.SDLActivity;

public class WiliwiliActivity extends SDLActivity
{
    protected static SurfaceView mpvSurface;
    private boolean inputTraceEnabled;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        inputTraceEnabled = (getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0;
        if (mBrokenLibraries) {
            return;
        }
        mSurface.getHolder().setFormat(PixelFormat.RGBA_8888);
        mSurface.setZOrderOnTop(true);
        mpvSurface = new SurfaceView(this);
        mpvSurface.getHolder().addCallback(new SurfaceHolder.Callback() {
            @Override
            public void surfaceCreated(SurfaceHolder holder) {
                nativeOnMpvSurfaceState(true);
            }

            @Override
            public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
            }

            @Override
            public void surfaceDestroyed(SurfaceHolder holder) {
                nativeOnMpvSurfaceState(false);
            }
        });
        mLayout.addView(mpvSurface, 0);

        PlatformUtils.borealisHandler = new BorealisHandler();
        _setAppScreenBrightness(_getSystemScreenBrightness());
        getContentResolver().registerContentObserver(
                Settings.System.getUriFor(Settings.System.SCREEN_BRIGHTNESS),
                true,
                brightnessObserver);
    }

    private void _setAppScreenBrightness(float value) {
        PlatformUtils.setAppScreenBrightness(this, value);
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (inputTraceEnabled) {
            Log.i("WiliwiliInput", "java-key action=" + event.getAction()
                    + " code=" + KeyEvent.keyCodeToString(event.getKeyCode())
                    + " scan=" + event.getScanCode() + " repeat=" + event.getRepeatCount()
                    + " device=" + event.getDeviceId() + " source=" + Integer.toHexString(event.getSource()));
        }
        if (handleRemoteBack(event)) {
            return true;
        }
        return super.dispatchKeyEvent(event);
    }

    private boolean handleRemoteBack(KeyEvent event) {
        if (mBrokenLibraries || event.getKeyCode() != KeyEvent.KEYCODE_BACK
                || event.isFromSource(InputDevice.SOURCE_GAMEPAD)) {
            return false;
        }
        InputDevice device = event.getDevice();
        if (device != null && device.supportsSource(InputDevice.SOURCE_GAMEPAD)) {
            return false;
        }
        int action = event.getAction();
        if (action != KeyEvent.ACTION_DOWN && action != KeyEvent.ACTION_UP) {
            return false;
        }
        if (inputTraceEnabled) {
            Log.i("WiliwiliInput", "remote-back route=keyboard action=" + action
                    + " repeat=" + event.getRepeatCount() + " device=" + event.getDeviceId());
        }
        // Air mice may advertise a joystick axis. Keep their short Back presses
        // in Borealis' keyboard latch instead of polling a transient pad state.
        if (action == KeyEvent.ACTION_UP) {
            onNativeKeyUp(KeyEvent.KEYCODE_BACK);
        } else if (event.getRepeatCount() == 0) {
            onNativeKeyDown(KeyEvent.KEYCODE_BACK);
        }
        return true;
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        if (inputTraceEnabled && event.getActionMasked() != MotionEvent.ACTION_MOVE) {
            Log.i("WiliwiliInput", "java-pointer action=" + MotionEvent.actionToString(event.getAction())
                    + " source=" + Integer.toHexString(event.getSource())
                    + " buttons=" + event.getButtonState() + " device=" + event.getDeviceId()
                    + " x=" + event.getX() + " y=" + event.getY());
        }
        return super.dispatchTouchEvent(event);
    }

    private float _getSystemScreenBrightness() {
        return PlatformUtils.getSystemScreenBrightness(this);
    }

    private final ContentObserver brightnessObserver = new ContentObserver(new Handler()) {
        @Override
        public void onChange(boolean selfChange) {
            _setAppScreenBrightness(_getSystemScreenBrightness());
        }
    };

    public static Surface getMpvSurface() {
        if (mpvSurface == null || !mpvSurface.getHolder().getSurface().isValid()) {
            return null;
        }
        return mpvSurface.getHolder().getSurface();
    }

    private static native void nativeOnMpvSurfaceState(boolean ready);

    public static void setMpvSurfaceLayout(int x, int y, int width, int height, boolean mirror) {
        if (mSingleton == null) {
            return;
        }
        mSingleton.runOnUiThread(() -> {
            if (mpvSurface == null) {
                return;
            }
            RelativeLayout.LayoutParams params = new RelativeLayout.LayoutParams(width, height);
            params.leftMargin = x;
            params.topMargin = y;
            mpvSurface.setLayoutParams(params);
            if (mirror) {
                mpvSurface.setScaleX(-1);
            } else {
                mpvSurface.setScaleX(1);
            }
        });
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();

        getContentResolver().unregisterContentObserver(brightnessObserver);

        // Android does not recommend using exit(0) directly,
        // but borealis heavily uses static variables,
        // which can cause some problems when reloading the program.

        // In SDL3, we can use SDL_HINT_ANDROID_ALLOW_RECREATE_ACTIVITY to control the behavior

        // In SDL2, Force exit of the app.
        System.exit(0);
    }

    @Override
    protected String[] getLibraries() {
        // Load SDL2 and borealis demo app
        return new String[] {
                "curl",
                "SDL2",
                "wiliwili"
        };
    }

}
