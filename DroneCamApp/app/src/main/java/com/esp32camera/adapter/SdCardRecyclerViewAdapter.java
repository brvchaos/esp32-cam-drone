package com.esp32camera.adapter;

import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ImageButton;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.recyclerview.widget.RecyclerView;

import com.esp32camera.R;
import com.esp32camera.model.SdFile;

import java.util.List;

public class SdCardRecyclerViewAdapter extends RecyclerView.Adapter<SdCardRecyclerViewAdapter.ViewHolder> {

    private List<SdFile> sdFiles;
    private OnItemClickListener onItemClickListener;

    public interface OnItemClickListener {
        void onDownloadClick(SdFile sdFile);
        void onPreviewClick(SdFile sdFile);
    }

    public void setOnItemClickListener(OnItemClickListener listener) {
        onItemClickListener = listener;
    }

    public SdCardRecyclerViewAdapter(List<SdFile> sdFiles) {
        this.sdFiles = sdFiles;
    }

    public void setSdFiles(List<SdFile> sdFiles) {
        this.sdFiles = sdFiles;
        notifyDataSetChanged();
    }

    public class ViewHolder extends RecyclerView.ViewHolder {
        private final TextView tvFileName;
        private final TextView tvFileSize;
        private final ImageView ivFileType;
        private final ImageButton btnDownload;
        private final ImageButton btnPreview;

        public ViewHolder(View view) {
            super(view);
            tvFileName = view.findViewById(R.id.tv_sd_file_name);
            tvFileSize = view.findViewById(R.id.tv_sd_file_size);
            ivFileType = view.findViewById(R.id.iv_sd_file_type);
            btnDownload = view.findViewById(R.id.btn_sd_download);
            btnPreview = view.findViewById(R.id.btn_sd_preview);

            btnDownload.setOnClickListener(v -> {
                if (onItemClickListener != null) {
                    onItemClickListener.onDownloadClick(getItem(getAdapterPosition()));
                }
            });
            btnPreview.setOnClickListener(v -> {
                if (onItemClickListener != null) {
                    onItemClickListener.onPreviewClick(getItem(getAdapterPosition()));
                }
            });
        }
    }

    @Override
    public ViewHolder onCreateViewHolder(ViewGroup parent, int viewType) {
        View view = LayoutInflater.from(parent.getContext()).inflate(R.layout.raw_sdcard_item, parent, false);
        return new ViewHolder(view);
    }

    @Override
    public void onBindViewHolder(ViewHolder holder, int position) {
        SdFile file = sdFiles.get(position);
        holder.tvFileName.setText(file.getName());
        holder.tvFileSize.setText(file.getReadableSize());

        String lower = file.getName().toLowerCase();
        if (lower.endsWith(".mp4") || lower.endsWith(".avi") || lower.endsWith(".mov")) {
            holder.ivFileType.setImageResource(R.drawable.ic_videocam);
        } else {
            holder.ivFileType.setImageResource(R.drawable.ic_photo_camera);
        }
    }

    @Override
    public int getItemCount() {
        return sdFiles == null ? 0 : sdFiles.size();
    }

    public SdFile getItem(int position) {
        return sdFiles.get(position);
    }
}
