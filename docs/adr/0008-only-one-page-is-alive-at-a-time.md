# Only one page is alive at a time

Switching pages deletes the old page's widgets and releases their Subscriptions before the next page's widgets are built. The page manager keeps no pool of built pages and no cache of the one just left. The page set as a whole can therefore describe far more topics than fit in the fixed number of Subscription slots or in the LVGL pool.

The trade-off is that every switch pays to rebuild, in return for memory and Subscription headroom the Board does not otherwise have (SRAM is nearly full, and the Subscription slots are few, of which the Page takes at most the widget count). Keeping neighbouring pages alive to make swipes cheaper would spend exactly the budget this decision protects, so it is not to be proposed without a new measurement of both.
