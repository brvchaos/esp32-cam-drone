package com.esp32camera.home.gallery;

import android.app.PendingIntent;
import android.content.IntentSender;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.MediaStore;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;

import androidx.activity.result.ActivityResultLauncher;
import androidx.activity.result.IntentSenderRequest;
import androidx.activity.result.contract.ActivityResultContracts;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.fragment.app.Fragment;
import androidx.recyclerview.widget.GridLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import com.esp32camera.MainPresenter;
import com.esp32camera.R;
import com.esp32camera.adapter.GalleryRecyclerViewAdapter;
import com.google.android.material.floatingactionbutton.FloatingActionButton;

import java.util.ArrayList;
import java.util.List;
import java.util.Set;

public class GalleryFragment extends Fragment implements GalleryContract.View {

    private View view;
    private MainPresenter mainPresenter;
    private GalleryPresenter galleryPresenter;
    private RecyclerView rv_gallery;
    private FloatingActionButton fab_delete_selected_gallery_items;
    private GalleryRecyclerViewAdapter galleryRecyclerViewAdapter;
    private ActivityResultLauncher<IntentSenderRequest> deleteRequestLauncher;

    public GalleryFragment(MainPresenter mainPresenter, GalleryPresenter galleryPresenter) {
        this.mainPresenter = mainPresenter;
        this.galleryPresenter = galleryPresenter;

        galleryPresenter.setView(this);
    }

    /**
     * First method where FragmentView is creating
     */
    @Override
    public View onCreateView(LayoutInflater inflater, ViewGroup container,
                             Bundle savedInstanceState) {
        // Inflate the layout for this fragment
        view = inflater.inflate(R.layout.fragment_gallery, container, false);
        return view;
    }

    /**
     * Second method where the view is ready to use
     */
    @Override
    public void onViewCreated(@NonNull View view, @Nullable Bundle savedInstanceState) {
        super.onViewCreated(view, savedInstanceState);

        fab_delete_selected_gallery_items = (FloatingActionButton) view.findViewById(R.id.fab_delete_selected_gallery_items);
        rv_gallery = (RecyclerView) view.findViewById(R.id.rv_gallery);


        setupRvGallery();

        setupOnListener();

        setupDeleteRequestLauncher();
    }


    @Override
    public void onStop() {
        super.onStop();
    }

    @Override
    public void onDestroyView() {
        super.onDestroyView();
        galleryPresenter.clearSelectedItems();
    }

    /**
     * method to setup recyclerView with all gallery images
     */
    private void setupRvGallery() {
        rv_gallery.setHasFixedSize(true);

        galleryRecyclerViewAdapter = new GalleryRecyclerViewAdapter(mainPresenter.getActivity(), mainPresenter, galleryPresenter, galleryPresenter.loadGalleryItems());

        rv_gallery.setLayoutManager(new GridLayoutManager(mainPresenter.getActivity(), 2));
        rv_gallery.setAdapter(galleryRecyclerViewAdapter);

        galleryRecyclerViewAdapter.setOnItemClickListener(new GalleryRecyclerViewAdapter.OnItemClickListener() {
            @Override
            public void onItemClick(View view, String galleryItemName) {
                if (galleryPresenter.getSelectedItems().isEmpty()) {
                    // 无选中项 -> 打开大图/视频预览
                    int pos = galleryPresenter.getGalleryItems().indexOf(galleryItemName);
                    if (pos < 0) pos = 0;
                    galleryPresenter.setViewPagerSelectedItem(pos);
                    mainPresenter.navigateToGalleryViewPagerFragment();
                } else {
                    // 有选中项 -> 复用 adapter 的选择逻辑（点击图像触发）
                    galleryRecyclerViewAdapter.toggleSelection(view, galleryItemName);
                }
            }

            @Override
            public void onItemLongClick(View view, String galleryItemName) {
                // 长按进入删除选择态
                galleryRecyclerViewAdapter.toggleSelection(view, galleryItemName);
            }
        });
    }

    private void setupOnListener() {
        fab_delete_selected_gallery_items.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                galleryPresenter.deleteSelectedItems();
            }
        });
    }

    /**
     * method to show delete button on item selected
     */
    @Override
    public void showDeleteButton() {
        if (fab_delete_selected_gallery_items.getVisibility() != View.VISIBLE)
            fab_delete_selected_gallery_items.setVisibility(View.VISIBLE);
    }

    /**
     * method to hide delete button on items deleted
     */
    @Override
    public void hideDeleteButton() {
        if (fab_delete_selected_gallery_items.getVisibility() != View.GONE)
            fab_delete_selected_gallery_items.setVisibility(View.GONE);
    }

    /**
     * method to refresh recyclerView on items deleted
     */
    @Override
    public void notifyOnItemsDelete() {
        fab_delete_selected_gallery_items.setVisibility(View.GONE);
        galleryRecyclerViewAdapter.notifyDataSetChanged();
    }

    /**
     * 注册系统删除授权回调。API 30+ 走 MediaStore.createDeleteRequest，
     * 用户在系统弹窗确认后，这里从磁盘重载列表并刷新，保证 UI 与文件系统一致。
     */
    private void setupDeleteRequestLauncher() {
        deleteRequestLauncher = registerForActivityResult(
                new ActivityResultContracts.StartIntentSenderForResult(),
                result -> reloadGalleryAfterDelete());
    }

    /**
     * 通过系统授权请求删除一组 MediaStore URI。
     * 集合为空（如文件已被兜底删除）则直接重载列表。
     */
    public void requestDeleteMedia(Set<Uri> uris) {
        if (uris == null || uris.isEmpty()) {
            reloadGalleryAfterDelete();
            return;
        }
        try {
            PendingIntent pendingIntent = MediaStore.createDeleteRequest(
                    mainPresenter.getActivity().getContentResolver(), uris);
            deleteRequestLauncher.launch(new IntentSenderRequest.Builder(pendingIntent.getIntentSender()).build());
        } catch (Exception e) {
            // 授权请求失败也重载，避免 UI 卡死
            reloadGalleryAfterDelete();
        }
    }

    /**
     * 删除完成后从磁盘重新加载相册列表，隐藏删除按钮并刷新适配器。
     */
    private void reloadGalleryAfterDelete() {
        List<String> fresh = galleryPresenter.loadGalleryItems();
        galleryRecyclerViewAdapter.updateItems(fresh);
        fab_delete_selected_gallery_items.setVisibility(View.GONE);
    }
}