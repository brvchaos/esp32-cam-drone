package com.esp32camera.home.gallery;

import android.content.ContentResolver;
import android.content.ContentUris;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.MediaStore;

import com.esp32camera.MainActivity;

import java.io.File;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

public class GalleryPresenter implements GalleryContract.Presenter {

    private final MainActivity mainActivity;
    private GalleryFragment galleryFragment;
    private List<String> galleryItems;
    private int selectedViewPagerItemPosition;
    private List<String> selectedItems;

    public GalleryPresenter(MainActivity mainActivity) {
        this.mainActivity = mainActivity;

        selectedItems = new ArrayList<>();
    }

    @Override
    public void setView(GalleryFragment galleryFragment) {
        this.galleryFragment = galleryFragment;
    }

    /**
     * method to load all galleryImagePaths from DCIM
     */
    @Override
    public List<String> loadGalleryItems() {
        galleryItems = new ArrayList<>();

        File dcimDir = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DCIM);
        File itemsDir = new File(dcimDir.getAbsolutePath() + "/EspCamera/");

        File[] items = itemsDir.listFiles();
        if (items != null) {
            for (File item : items) {
                galleryItems.add(item.getAbsolutePath());
            }
        }

        return galleryItems;
    }

    @Override
    public List<String> getGalleryItems() {
        return galleryItems;
    }

    /**
     * method to save the current image/position to show the correct item in ViewPager and not the first item
     */
    @Override
    public void setViewPagerSelectedItem(int selectedViewPagerItemPosition) {
        this.selectedViewPagerItemPosition = selectedViewPagerItemPosition;
    }

    @Override
    public int getViewPagerSelectedItem() {
        return selectedViewPagerItemPosition;
    }

    @Override
    public void showDeleteButton() {
        galleryFragment.showDeleteButton();
    }

    @Override
    public void hideDeleteButton() {
        galleryFragment.hideDeleteButton();
    }

    /**
     * method to delete the selected images from gallery
     *
     * Android 10（API 29）仍可使用传统 File.delete()（requestLegacyExternalStorage 生效）。
     * Android 11+（API 30）启用分区存储，直接 File.delete() 会失败，必须走系统授权的
     * MediaStore.createDeleteRequest；删除后由 GalleryFragment 从磁盘重载，保证列表与文件系统一致。
     */
    @Override
    public void deleteSelectedItems() {
        if (selectedItems == null || selectedItems.isEmpty()) {
            return;
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            // API 30+：作用域存储，交给系统授权删除
            Set<Uri> uris = resolveMediaUris();
            selectedItems.clear();
            if (galleryFragment != null) {
                galleryFragment.requestDeleteMedia(uris);
            }
        } else {
            // API <= 29：传统删除（Android 10 上 requestLegacyExternalStorage 生效）
            legacyDelete();
            selectedItems.clear();
            if (galleryFragment != null) {
                galleryFragment.notifyOnItemsDelete();
            }
        }
    }

    /**
     * 传统删除：直接 File.delete()，成功后从内存列表移除。
     */
    private void legacyDelete() {
        for (String item : selectedItems) {
            boolean deleted = new File(item).delete();
            if (deleted && galleryItems != null) {
                galleryItems.remove(item);
            }
        }
    }

    /**
     * 通过 MediaStore 按文件路径解析出内容 URI 集合，供 createDeleteRequest 使用。
     * 解析失败时退而求其次直接尝试 File.delete()。
     */
    private Set<Uri> resolveMediaUris() {
        Set<Uri> uris = new HashSet<>();
        ContentResolver cr = mainActivity.getContentResolver();
        Uri collection = (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q)
                ? MediaStore.Files.getContentUri(MediaStore.VOLUME_EXTERNAL)
                : MediaStore.Files.getContentUri("external");
        for (String path : selectedItems) {
            Uri uri = null;
            Cursor cursor = null;
            try {
                cursor = cr.query(collection,
                        new String[]{ MediaStore.Files.FileColumns._ID },
                        MediaStore.Files.FileColumns.DATA + "=?",
                        new String[]{ path },
                        null);
                if (cursor != null && cursor.moveToFirst()) {
                    long id = cursor.getLong(cursor.getColumnIndexOrThrow(MediaStore.Files.FileColumns._ID));
                    uri = ContentUris.withAppendedId(collection, id);
                }
            } catch (Exception ignore) {
                // 查询失败则回退到直接删除
            } finally {
                if (cursor != null) cursor.close();
            }
            if (uri != null) {
                uris.add(uri);
            } else {
                // 无法解析 MediaStore URI，仍尝试直接删除（部分机型/旧文件可成功）
                new File(path).delete();
            }
        }
        return uris;
    }

    @Override
    public void setSelectedItem(String item) {
        selectedItems.add(item);
    }

    @Override
    public List<String> getSelectedItems() {
        return selectedItems;
    }

    @Override
    public void removeSelectedItem(String item) {
        selectedItems.remove(item);
    }

    @Override
    public void clearSelectedItems() {
        selectedItems.clear();
    }
}