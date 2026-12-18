// SPDX-License-Identifier: GPL-3.0-or-later
package io.yomiocr.app;

import android.content.Context;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.text.InputType;
import android.util.DisplayMetrics;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.SeekBar;
import android.widget.Switch;
import android.widget.TextView;

/**
 * Componentes visuales oscuros compartidos por SettingsActivity y MainActivity (sin dependencias
 * externas ni cambios en EGL).
 */
public final class UiStyle {
    public static final int C_BG = Color.parseColor("#14141B");
    public static final int C_CARD = Color.parseColor("#1E1E2A");
    public static final int C_CARD_BORDER = Color.parseColor("#2E2E40");
    public static final int C_INPUT = Color.parseColor("#151520");
    public static final int C_TEXT = Color.parseColor("#E8E8F0");
    public static final int C_MUTED = Color.parseColor("#989CB2");
    public static final int C_ACCENT = Color.parseColor("#8A8AB8");
    public static final int C_ACCENT_SOFT = Color.parseColor("#2A2B40");
    public static final int C_BLUE = Color.parseColor("#9BB7E8");
    public static final int C_OK = Color.parseColor("#57B87A");
    public static final int C_OK_BG = Color.parseColor("#1A3326");
    public static final int C_WARN = Color.parseColor("#E5B567");
    public static final int C_WARN_BG = Color.parseColor("#352A18");
    public static final int C_DANGER = Color.parseColor("#D96B6B");
    public static final int C_DANGER_BG = Color.parseColor("#361E22");

    private final Context ctx;
    private final float d;

    public UiStyle(Context ctx) {
        this.ctx = ctx;
        DisplayMetrics dm = ctx.getResources().getDisplayMetrics();
        this.d = dm.density > 0 ? dm.density : 2.0f;
    }

    public int dp(int v) {
        return Math.round(v * d);
    }

    public GradientDrawable rounded(int fill, int stroke, int radiusDp) {
        GradientDrawable g = new GradientDrawable();
        g.setColor(fill);
        g.setCornerRadius(dp(radiusDp));
        if (stroke != 0) g.setStroke(dp(1), stroke);
        return g;
    }

    public LinearLayout card(LinearLayout parent, String titulo) {
        LinearLayout box = new LinearLayout(ctx);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setBackground(rounded(C_CARD, C_CARD_BORDER, 14));
        box.setPadding(dp(16), dp(14), dp(16), dp(14));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.bottomMargin = dp(12);
        parent.addView(box, lp);

        if (titulo != null && !titulo.isEmpty()) {
            TextView tv = new TextView(ctx);
            tv.setText(titulo);
            tv.setTextColor(C_BLUE);
            tv.setTextSize(14f);
            tv.setTypeface(Typeface.DEFAULT_BOLD);
            tv.setPadding(0, 0, 0, dp(10));
            box.addView(tv);
        }
        return box;
    }

    public View divider(LinearLayout parent) {
        View v = new View(ctx);
        v.setBackgroundColor(C_CARD_BORDER);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(1));
        lp.topMargin = dp(8);
        lp.bottomMargin = dp(8);
        parent.addView(v, lp);
        return v;
    }

    public Button button(String text, boolean primary) {
        Button b = new Button(ctx);
        b.setText(text);
        b.setAllCaps(false);
        b.setTextSize(14.5f);
        b.setTypeface(primary ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
        b.setTextColor(primary ? Color.WHITE : C_TEXT);
        b.setBackground(rounded(primary ? C_ACCENT : C_ACCENT_SOFT,
                primary ? 0 : C_CARD_BORDER, 10));
        b.setPadding(dp(14), dp(10), dp(14), dp(10));
        b.setMinHeight(dp(46));
        return b;
    }

    public Button smallButton(String text, int bg, int fg) {
        Button b = new Button(ctx);
        b.setText(text);
        b.setAllCaps(false);
        b.setTextSize(12.5f);
        b.setTextColor(fg);
        b.setBackground(rounded(bg, 0, 8));
        b.setPadding(dp(12), dp(6), dp(12), dp(6));
        b.setMinHeight(dp(36));
        b.setMinWidth(0);
        return b;
    }

    public TextView badge(String text, int bg, int fg) {
        TextView tv = new TextView(ctx);
        tv.setText(text);
        tv.setTextColor(fg);
        tv.setTextSize(12f);
        tv.setTypeface(Typeface.DEFAULT_BOLD);
        tv.setBackground(rounded(bg, 0, 8));
        tv.setPadding(dp(10), dp(4), dp(10), dp(4));
        return tv;
    }

    public EditText textField(LinearLayout parent, String label, String hint, String value) {
        TextView tv = new TextView(ctx);
        tv.setText(label);
        tv.setTextColor(C_MUTED);
        tv.setTextSize(12.5f);
        tv.setPadding(0, dp(6), 0, dp(4));
        parent.addView(tv);

        EditText ed = new EditText(ctx);
        ed.setText(value);
        ed.setHint(hint);
        ed.setHintTextColor(Color.parseColor("#5C6078"));
        ed.setTextColor(C_TEXT);
        ed.setTextSize(14.5f);
        ed.setSingleLine(true);
        ed.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        ed.setBackground(rounded(C_INPUT, C_CARD_BORDER, 10));
        ed.setPadding(dp(12), dp(10), dp(12), dp(10));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.bottomMargin = dp(4);
        parent.addView(ed, lp);
        return ed;
    }

    public Switch switchRow(LinearLayout parent, String title, String subtitle, boolean checked) {
        LinearLayout row = new LinearLayout(ctx);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(0, dp(6), 0, dp(6));

        LinearLayout texts = new LinearLayout(ctx);
        texts.setOrientation(LinearLayout.VERTICAL);
        LinearLayout.LayoutParams tlp = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        tlp.rightMargin = dp(10);

        TextView tvT = new TextView(ctx);
        tvT.setText(title);
        tvT.setTextColor(C_TEXT);
        tvT.setTextSize(14.5f);
        texts.addView(tvT);

        if (subtitle != null && !subtitle.isEmpty()) {
            TextView tvS = new TextView(ctx);
            tvS.setText(subtitle);
            tvS.setTextColor(C_MUTED);
            tvS.setTextSize(12f);
            texts.addView(tvS);
        }
        row.addView(texts, tlp);

        Switch sw = new Switch(ctx);
        sw.setChecked(checked);
        row.addView(sw);

        row.setOnClickListener(v -> sw.toggle());
        parent.addView(row);
        return sw;
    }

    public interface ValueFormatter {
        String format(int value);
    }

    public static final class SliderHolder {
        public final SeekBar bar;
        public final int min, step;

        SliderHolder(SeekBar bar, int min, int step) {
            this.bar = bar;
            this.min = min;
            this.step = step;
        }

        public int value() {
            return min + bar.getProgress() * step;
        }
    }

    public SliderHolder sliderRow(LinearLayout parent, String label, int min, int max, int step,
                                  int current, ValueFormatter fmt) {
        LinearLayout header = new LinearLayout(ctx);
        header.setOrientation(LinearLayout.HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);
        header.setPadding(0, dp(6), 0, dp(2));

        TextView tvL = new TextView(ctx);
        tvL.setText(label);
        tvL.setTextColor(C_TEXT);
        tvL.setTextSize(14f);
        header.addView(tvL, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        int clamped = Math.max(min, Math.min(max, current));
        TextView tvVal = badge(fmt.format(clamped), C_ACCENT_SOFT, C_BLUE);
        header.addView(tvVal);
        parent.addView(header);

        SeekBar sb = new SeekBar(ctx);
        int steps = Math.max(1, (max - min) / step);
        sb.setMax(steps);
        sb.setProgress((clamped - min) / step);
        sb.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override
            public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) {
                tvVal.setText(fmt.format(min + progress * step));
            }

            @Override
            public void onStartTrackingTouch(SeekBar seekBar) {}

            @Override
            public void onStopTrackingTouch(SeekBar seekBar) {}
        });
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.bottomMargin = dp(6);
        parent.addView(sb, lp);
        return new SliderHolder(sb, min, step);
    }
}
