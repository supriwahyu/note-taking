package com.skyrimnotes.app;

import android.app.NativeActivity;
import android.content.Context;
import android.os.Bundle;
import android.text.InputType;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;

public class MainActivity extends NativeActivity {
    static {
        System.loadLibrary("skyrimnotes");
    }

    private static native void nativeOnText(String text);
    private static native void nativeOnKey(int keyCode);

    private View imeView;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        imeView = new View(this) {
            @Override
            public boolean onCheckIsTextEditor() {
                return true;
            }

            @Override
            public InputConnection onCreateInputConnection(EditorInfo outAttrs) {
                outAttrs.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
                outAttrs.imeOptions = EditorInfo.IME_FLAG_NO_EXTRACT_UI | EditorInfo.IME_ACTION_DONE;
                return new BaseInputConnection(this, false) {
                    @Override
                    public boolean commitText(CharSequence text, int newCursorPosition) {
                        if (text != null && text.length() > 0) {
                            nativeOnText(text.toString());
                        }
                        return true;
                    }

                    @Override
                    public boolean setComposingText(CharSequence text, int newCursorPosition) {
                        if (text != null && text.length() > 0) {
                            nativeOnText(text.toString());
                        }
                        return true;
                    }

                    @Override
                    public boolean deleteSurroundingText(int beforeLength, int afterLength) {
                        for (int i = 0; i < beforeLength; i++) {
                            nativeOnKey(KeyEvent.KEYCODE_DEL);
                        }
                        return true;
                    }

                    @Override
                    public boolean sendKeyEvent(KeyEvent event) {
                        if (event != null && event.getAction() == KeyEvent.ACTION_DOWN) {
                            int code = event.getKeyCode();
                            if (code == KeyEvent.KEYCODE_DEL ||
                                code == KeyEvent.KEYCODE_ENTER ||
                                code == KeyEvent.KEYCODE_NUMPAD_ENTER ||
                                code == KeyEvent.KEYCODE_DPAD_LEFT ||
                                code == KeyEvent.KEYCODE_DPAD_RIGHT) {
                                nativeOnKey(code);
                                return true;
                            }
                            int uni = event.getUnicodeChar();
                            if (uni >= 32 && uni < 127) {
                                nativeOnText(String.valueOf((char) uni));
                                return true;
                            }
                        }
                        return super.sendKeyEvent(event);
                    }

                    @Override
                    public boolean performEditorAction(int actionCode) {
                        nativeOnKey(KeyEvent.KEYCODE_ENTER);
                        return true;
                    }
                };
            }
        };
        imeView.setFocusable(true);
        imeView.setFocusableInTouchMode(true);
        imeView.setOnKeyListener(new View.OnKeyListener() {
            @Override
            public boolean onKey(View v, int keyCode, KeyEvent event) {
                if (event.getAction() == KeyEvent.ACTION_DOWN) {
                    if (keyCode == KeyEvent.KEYCODE_DEL ||
                        keyCode == KeyEvent.KEYCODE_ENTER ||
                        keyCode == KeyEvent.KEYCODE_NUMPAD_ENTER ||
                        keyCode == KeyEvent.KEYCODE_DPAD_LEFT ||
                        keyCode == KeyEvent.KEYCODE_DPAD_RIGHT) {
                        nativeOnKey(keyCode);
                        return true;
                    }
                    int uni = event.getUnicodeChar();
                    if (uni >= 32 && uni < 127) {
                        nativeOnText(String.valueOf((char) uni));
                        return true;
                    }
                }
                return false;
            }
        });
        addContentView(imeView, new ViewGroup.LayoutParams(1, 1));
    }

    public void showKeyboard(final boolean show) {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
                if (imm == null || imeView == null) return;
                if (show) {
                    imeView.requestFocus();
                    imm.showSoftInput(imeView, InputMethodManager.SHOW_FORCED);
                } else {
                    imm.hideSoftInputFromWindow(imeView.getWindowToken(), 0);
                }
            }
        });
    }
}
